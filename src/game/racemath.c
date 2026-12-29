/* Leaf functions of the race logic, compared bit for bit with the original (harness\racetest.c): the corridor
 * of a checkpoint edge (0x4e9af0) and its containment test (0x4ebcb0), the distance along the track (0x4ebad0,
 * 0x4ebb00, 0x4eb7a0, 0x4eb7c0), the checkpoint distance (0x4eaa40 / 0x4eb6c0), the average speed (0x4eae00), the
 * placing order (0x4eaee0) and the cockpit's rectangle scaling (0x4b13c0).
 * The original keeps intermediate values on the x87 stack (53-bit precision); the doubles here follow the
 * disassembly's order of operations and where it stores to float. */
#include <math.h>
#include "racelogic.h"

/* @ 0x4e9af0 (after its 0x4e9d90 call, whose results are width / height / expand)  the corridor from mark a to
 * mark b, 17 floats: [0..2] a, [3..5] the unit direction a -> b, [6..8] the up axis (the world's up (0, 1, 0)
 * 0x55e9a0 less its part along the direction, normalised) times 2 height, [9..11] the side axis (direction x up as
 * coded) times 2 width, [12] the length, [13] expand, [14] the distance along the track at a (filled by
 * 0x4e96d0), [15] |side|^2, [16] |up|^2. A vector is not normalised when its length is under 1e-6 or within 1e-6
 * of 1. */
int corridorBuild(float *c, const float *a, const float *b, float width, float height, float expand)
{
    float *dir = c + 3, *up = c + 6, *side = c + 9, l, d, t[3];
    double dx, dy, dz, k;
    if (!c || !a || !b)
        return 0;
    c[0] = a[0], c[1] = a[1], c[2] = a[2];
    dx = (double)a[0] - (double)b[0];
    dy = (double)a[1] - (double)b[1];
    dz = (double)a[2] - (double)b[2];
    c[13] = expand;
    c[12] = (float)sqrt(dz * dz + dy * dy + dx * dx);
    dir[0] = b[0] - a[0];
    dir[1] = b[1] - a[1];
    dir[2] = b[2] - a[2];
    l = (float)sqrt((double)dir[2] * dir[2] + (double)dir[1] * dir[1] + (double)dir[0] * dir[0]);
    if (!(l < 1e-06f) && !(fabs((double)l - 1.0) < (double)1e-06f)) {
        k = 1.0 / (double)l;
        dir[0] = (float)(k * dir[0]);
        dir[1] = (float)(k * dir[1]);
        dir[2] = (float)(k * dir[2]);
    }
    d = dir[1];                         /* 0x40f6f0: the dot product with (0, 1, 0) */
    t[0] = dir[0] * d;                  /* 0x40f6c0 */
    t[1] = dir[1] * d;
    t[2] = dir[2] * d;
    up[0] = 0.0f - t[0];                /* 0x40f690 */
    up[1] = 1.0f - t[1];
    up[2] = 0.0f - t[2];
    l = (float)sqrt((double)up[2] * up[2] + (double)up[1] * up[1] + (double)up[0] * up[0]);
    if (!(l < 1e-06f) && !(fabs((double)l - 1.0) < (double)1e-06f)) {
        k = 1.0 / (double)l;
        up[0] = (float)(k * up[0]);
        up[1] = (float)(k * up[1]);
        up[2] = (float)(k * up[2]);
    }
    side[0] = (float)((double)up[2] * dir[1] - (double)dir[2] * up[1]);
    side[1] = (float)((double)dir[2] * up[0] - (double)dir[0] * up[2]);
    side[2] = (float)((double)dir[0] * up[1] - (double)up[0] * dir[1]);
    k = (double)height + (double)height;
    up[0] = (float)(k * up[0]);
    up[1] = (float)(k * up[1]);
    up[2] = (float)(k * up[2]);
    k = (double)width + (double)width;
    side[0] = (float)(k * side[0]);
    side[1] = (float)(k * side[1]);
    side[2] = (float)(k * side[2]);
    c[16] = (float)((double)up[2] * up[2] + (double)up[1] * up[1] + (double)up[0] * up[0]);
    c[15] = (float)((double)side[2] * side[2] + (double)side[1] * side[1] + (double)side[0] * side[0]);
    return 1;
}

/* @ 0x4ebcb0  the car's origin against a corridor, r = pos - a: |r . up / [16]| <= 0.5, |r . side / [15]| <= 0.5
 * (within +- height and +- width) and -expand <= r . dir < length + expand; the fraction along it is r . dir
 * clamped to 0 .. length, over the length */
int corridorContains(const float *pos, const float *c, float *frac)
{
    float rx = pos[0] - c[0], ry = pos[1] - c[1], rz;
    double rze = (double)pos[2] - (double)c[2], d;
    rz = (float)rze;                    /* (the first product uses the unrounded z, 0x4ebced fst) */
    if (fabs((rze * c[8] + (double)ry * c[7] + (double)rx * c[6]) / c[16]) > 0.5)
        return 0;
    if (fabs(((double)rz * c[11] + (double)ry * c[10] + (double)rx * c[9]) / c[15]) > 0.5)
        return 0;
    d = (double)rz * c[5] + (double)ry * c[4] + (double)rx * c[3];
    if (d < -(double)c[13])
        return 0;
    if (!(d < (double)c[13] + (double)c[12]))
        return 0;
    if (!(d > 0.0))
        d = 0.0;
    if (!(d < (double)c[12]))
        d = c[12];
    *frac = (float)(d / c[12]);
    return 1;
}

/* @ 0x4ebad0  the distance along the track at a fraction of a corridor, and from there to the checkpoint */
void corridorDistance(float cum, float len, float frac, float distAtCp, float *dist, float *toCp)
{
    double v = (double)len * (double)frac + (double)cum;    /* (stays unrounded for the difference) */
    *dist = (float)v;
    if (toCp)
        *toCp = (float)((double)distAtCp - v);
}

/* @ 0x4ebb00  the same for a corridor that is not the one before the next checkpoint: the difference wrapped to
 * +- half the track; returns 1 when the checkpoint is ahead */
int corridorDistanceWrapped(float cum, float len, float frac, float distAtCp, float trackLen, float *dist,
                            float *toCp)
{
    float v;
    double d;
    corridorDistance(cum, len, frac, distAtCp, &v, 0);
    d = (double)distAtCp - (double)v;
    if ((double)trackLen * 0.5 < fabs(d))
        d = d - (d < 0.0 ? -1.0 : 1.0) * (double)trackLen;
    *dist = (float)((double)distAtCp - fabs(d));
    *toCp = (float)fabs(d);
    return d < 0.0 ? 0 : 1;
}

/* @ 0x4eb7a0  the distance since the start line was first crossed: length x (lap - 1) + d (returned unrounded) */
double raceAbsDistance(float trackLen, int lap, float d)
{
    return (double)trackLen * (double)(lap - 1) + (double)d;
}

/* @ 0x4eb7c0  its inverse: d - length x (lap - 1) */
double raceLapDistance(float trackLen, int lap, float d)
{
    return (double)d - (double)trackLen * (double)(lap - 1);
}

/* the 3D distance of the checkpoint tests (0x4eaa77 / 0x4eb6f6): the differences stay unrounded */
float racePointDist(const float *a, const float *b)
{
    double dx = (double)a[0] - (double)b[0], dy = (double)a[1] - (double)b[1], dz = (double)a[2] - (double)b[2];
    return (float)sqrt(dz * dz + dy * dy + dx * dx);
}

/* @ 0x4eae00  the racer's average speed. Racing: the distance covered over the race time (0 at time 0), in the
 * first minute blended with 7 m/s by time / 60; 7 in the ghost / network races (0x149a710 & 0xc0). Not racing
 * (not in mode 10): 7 until it has finished, then the whole race's length over its time. */
void raceAvgSpeed(RACERREC *r, float trackLen, int mode, int laps, unsigned gameFlags)
{
    if (r->state == 1) {
        double v = (double)trackLen * (double)(r->lap - 1) + (double)r->lapDist;
        if (fabs((double)r->raceTime) < (double)1e-06f)
            r->avgSpeed = 0.0f;
        else
            r->avgSpeed = (float)(v / (double)r->raceTime);
        if (gameFlags & 0xc0) {
            r->avgSpeed = 7.0f;
            return;
        }
        if (r->raceTime < 60.0f) {
            double k = (double)r->raceTime * (double)0.016666668f;
            r->avgSpeed = (float)((1.0 - k) * 7.0 + k * (double)r->avgSpeed);
        }
        return;
    }
    if (mode == 10)
        return;
    if (r->state != 2) {
        r->avgSpeed = 7.0f;
        return;
    }
    if (!(fabs((double)r->raceTime) < (double)1e-06f)) {
        float n = (float)laps;
        r->avgSpeed = (float)((double)trackLen * (double)n / (double)r->raceTime);
    }
}

/* @ 0x4eaee0  the placing order (qsort, ascending): finished cars first, then the racing, then the waiting ones;
 * finished cars by race time (mode 10: by their place), the others by the larger total distance. Never 0. */
int racerCompareMode(const RACERREC *a, const RACERREC *b, int mode)
{
    int d = b->state - a->state;
    if (d)
        return d;
    if (a->state == 2) {
        if (mode == 10)
            return b->place <= a->place ? 1 : -1;
        if (a->raceTime < b->raceTime)
            return -1;
    } else if (b->total < a->total) {
        return -1;
    }
    return 1;
}

/* @ 0x4b13c0  a rectangle scaled about its centre; 0 when the scale is under 1e-6 (nothing to draw) */
int rectScaleAboutCentre(float *rect, float scale)
{
    double cx, w;
    float cy, h;
    if (scale < 1e-06f)
        return 0;
    if (fabs((double)scale - 1.0) < (double)1e-06f)
        return 1;
    cx = ((double)rect[2] + (double)rect[0]) * 0.5;
    cy = (float)(((double)rect[3] + (double)rect[1]) * 0.5);
    w = ((double)rect[2] - (double)rect[0]) * 0.5;
    h = (float)(((double)rect[3] - (double)rect[1]) * 0.5);
    w = w * (double)scale;
    h = (float)((double)h * (double)scale);
    rect[0] = (float)(cx - w);
    rect[1] = (float)((double)cy - (double)h);
    rect[2] = (float)(w + cx);
    rect[3] = (float)((double)h + (double)cy);
    return 1;
}

/* ---- the gauges (0x4b1720): their values and the dials' geometry ---- */

double x87_tan(double x);                                           /* fptan (src\math\x87.c) */
double x87_cos(double x);
double x87_sin(double x);
double vecAngle(const float *a, const float *b);                    /* 0x410130 */
void vecRotateAxis(const float *v, const float *axis, float deg, float *out);      /* 0x415890 */

/* @ 0x50b570 (after the object checks; vel = car data + 0x58e0)  the speed for the gauge in km/h: |v| * 3.6 while
 * the velocity is within 30 degrees of the horizontal plane (or shorter than 1e-6); steeper, the part of v along
 * the horizontal heading tilted 30 degrees up or down */
double gaugeSpeedKmh(const float *vel)
{
    static const float up[3] = {0.0f, 1.0f, 0.0f};                  /* 0x55e9a0 */
    float v[3], n[3], s[3], t[3], o[3], l;
    double k;
    v[0] = vel[0], v[1] = vel[1], v[2] = vel[2];
    n[0] = v[0], n[1] = v[1], n[2] = v[2];
    l = (float)sqrt((double)v[2] * v[2] + (double)v[1] * v[1] + (double)v[0] * v[0]);
    if (l < 1e-06f)
        goto plain;
    if (!(fabs((double)l - (double)1.0f) < (double)1e-06f)) {
        k = (double)1.0f / (double)l;
        n[0] = (float)((double)v[0] * k);
        n[1] = (float)(k * (double)n[1]);
        n[2] = (float)((double)n[2] * k);
    }
    if (!(fabs(vecAngle(v, up) - (double)90.0f) > (double)30.0f))
        goto plain;
    s[0] = (float)((double)up[2] * n[1] - (double)n[2] * up[1]);
    s[1] = (float)((double)n[2] * up[0] - (double)up[2] * n[0]);
    s[2] = (float)((double)up[1] * n[0] - (double)up[0] * n[1]);
    l = (float)sqrt((double)s[2] * s[2] + (double)s[1] * s[1] + (double)s[0] * s[0]);
    if (l < 1e-06f)
        return (double)0.0f;
    if (!(fabs((double)l - (double)1.0f) < (double)1e-06f)) {
        k = (double)1.0f / (double)l;
        s[0] = (float)((double)s[0] * k);
        s[1] = (float)((double)s[1] * k);
        s[2] = (float)((double)s[2] * k);
    }
    t[0] = (float)((double)s[2] * up[1] - (double)s[1] * up[2]);
    t[1] = (float)((double)up[2] * s[0] - (double)s[2] * up[0]);
    t[2] = (float)((double)s[1] * up[0] - (double)up[1] * s[0]);
    vecRotateAxis(t, s, n[1] > 0.0f ? 30.0f : -30.0f, o);
    vecAngle(n, o);                     /* (called, its result dropped) */
    return ((double)v[2] * o[2] + (double)v[1] * o[1] + (double)v[0] * o[0]) * (double)3.6f;
plain:
    return sqrt((double)v[2] * v[2] + (double)v[1] * v[1] + (double)v[0] * v[0]) * (double)3.6f;
}

/* @ 0x50b8b0 (the arithmetic; top = ENGINE[model] + 0xc, factor = ENGINE[model] + 0x2c + 4 * the car's resonator
 * level, car data + 0xe454 + model * 0xb0)  the speed gauge's second value: the top speed with the resonator,
 * 0 .. 50, rounded (+ 0.5, truncated) */
double gaugeSpeedMark(float top, float factor)
{
    double v = (double)top * (double)factor;
    if (v < (double)0.0f)
        v = (double)0.0f;
    else if (v > (double)50.0f)
        v = (double)50.0f;
    return (double)(int)(v + (double)0.5f);
}

/* @ 0x4b28a0  the dial's lit sector as a fan: from the angle -45 degrees (the rectangle's lower right corner)
 * anticlockwise to `ang` (angles as in mathematics: 0 right, 90 up), at most to 135 (the upper left corner).
 * rect: the dial {x0, y0, x1, y1}; centre: its middle; uv / pos: up to 4 pairs; 0 (n 0) when ang <= -45. */
int dialSectorA(float ang, const float *rect, const float *centre, float *uv, float *pos, int *n)
{
    float t;
    double u;
    if (ang <= -45.0f) {
        *n = 0;
        return 0;
    }
    uv[0] = 1.0f, uv[1] = 1.0f;
    pos[0] = rect[2], pos[1] = rect[3];
    if (!(ang < 135.0f)) {
        uv[2] = 0.0f, uv[3] = 0.0f;
        pos[2] = rect[0], pos[3] = rect[1];
        uv[4] = 1.0f, uv[5] = 0.0f;
        pos[4] = rect[2], pos[5] = rect[1];
        *n = 3;
        return 1;
    }
    uv[2] = 0.5f, uv[3] = 0.5f;
    pos[2] = centre[0], pos[3] = centre[1];
    if (fabs((double)ang - (double)45.0f) < (double)1e-06f) {
        uv[4] = 1.0f, uv[5] = 0.0f;
        pos[4] = rect[2], pos[5] = rect[1];
        *n = 3;
        return 1;
    }
    t = (float)x87_tan((double)ang * (double)0.017453292f);
    if (ang <= 45.0f) {
        uv[4] = 1.0f;
        uv[5] = (float)(((double)t - (double)1.0f) * (double)-0.5f);
        pos[4] = rect[2];
        pos[5] = (float)(((double)rect[3] - (double)rect[1]) * (double)uv[5] + (double)rect[1]);
        *n = 3;
        return 1;
    }
    u = ((double)1.0f / (double)t - (double)-1.0f) * (double)0.5f;
    uv[4] = (float)u;
    uv[5] = 0.0f;
    pos[4] = (float)(((double)rect[2] - (double)rect[0]) * u + (double)rect[0]);
    pos[5] = rect[1];
    uv[6] = 1.0f, uv[7] = 0.0f;
    pos[6] = rect[2], pos[7] = rect[1];
    *n = 4;
    return 1;
}

/* @ 0x4b2ad0  the dial's second sector as a fan. flag != 0: from 135 degrees (the upper left corner, uv 0 0)
 * clockwise down to `ang`, at most to -45 (nothing when ang >= 135). flag == 0: from the lower right corner
 * clockwise from -35 down to -225 (nothing when ang >= -35). */
int dialSectorB(float ang, const float *rect, const float *centre, float *uv, float *pos, int *n, int flag)
{
    float t;
    double u;
    if (flag) {
        if (!(ang < 135.0f)) {
            *n = 0;
            return 0;
        }
        uv[0] = 0.0f, uv[1] = 0.0f;
        pos[0] = rect[0], pos[1] = rect[1];
        if (!(ang > -45.0f)) {
            uv[2] = 1.0f, uv[3] = 1.0f;
            pos[2] = rect[2], pos[3] = rect[3];
            uv[4] = 1.0f, uv[5] = 0.0f;
            pos[4] = rect[2];
            pos[5] = rect[1];
        } else {
            uv[2] = 0.5f, uv[3] = 0.5f;
            pos[2] = centre[0], pos[3] = centre[1];
            if (fabs((double)ang - (double)45.0f) < (double)1e-06f) {
                uv[4] = 1.0f, uv[5] = 0.0f;
                pos[4] = rect[2];
                pos[5] = rect[1];
            } else {
                t = (float)x87_tan((double)ang * (double)0.017453292f);
                if (ang < 45.0f) {
                    uv[4] = 1.0f;
                    uv[5] = (float)(((double)t - (double)1.0f) * (double)-0.5f);
                    pos[4] = rect[2];
                    pos[5] = (float)(((double)rect[3] - (double)rect[1]) * (double)uv[5] + (double)rect[1]);
                    uv[6] = 1.0f, uv[7] = 0.0f;
                    pos[6] = rect[2], pos[7] = rect[1];
                    *n = 4;
                    return 1;
                }
                u = ((double)1.0f / (double)t - (double)-1.0f) * (double)0.5f;
                uv[4] = (float)u;
                uv[5] = 0.0f;
                pos[4] = (float)(((double)rect[2] - (double)rect[0]) * u + (double)rect[0]);
                pos[5] = rect[1];
            }
        }
        *n = 3;
        return 1;
    }
    if (!(ang < -35.0f)) {
        *n = 0;
        return 0;
    }
    uv[0] = 1.0f, uv[1] = 1.0f;
    pos[0] = rect[2], pos[1] = rect[3];
    if (!(ang > -225.0f)) {
        uv[2] = 0.0f, uv[3] = 0.0f;
        pos[2] = rect[0], pos[3] = rect[1];
        uv[4] = 0.0f, uv[5] = 1.0f;
        pos[4] = rect[0];
    } else {
        uv[2] = 0.5f, uv[3] = 0.5f;
        pos[2] = centre[0], pos[3] = centre[1];
        if (fabs((double)ang - (double)-135.0f) < (double)1e-06f) {
            uv[4] = 0.0f, uv[5] = 1.0f;
            pos[4] = rect[0];
        } else {
            t = (float)x87_tan((double)ang * (double)0.017453292f);
            if (ang < -135.0f) {
                uv[4] = 0.0f;
                uv[5] = (float)((-(double)t - (double)1.0f) * (double)-0.5f);
                pos[4] = rect[0];
                pos[5] = (float)(((double)rect[3] - (double)rect[1]) * (double)uv[5] + (double)rect[1]);
                uv[6] = 0.0f, uv[7] = 1.0f;
                pos[6] = rect[0], pos[7] = rect[3];
                *n = 4;
                return 1;
            }
            u = ((double)-1.0f / (double)t - (double)-1.0f) * (double)0.5f;
            uv[4] = (float)u;
            uv[5] = 1.0f;
            pos[4] = (float)(((double)rect[2] - (double)rect[0]) * u + (double)rect[0]);
        }
    }
    pos[5] = rect[3];
    *n = 3;
    return 1;
}

/* @ 0x4b2490 (the geometry)  a needle: the sub-rectangle `part` {x0, y0, x1, y1} of the dial `rect` (fractions of
 * the dial), in pixels about the dial's centre, turned by ang - 90 degrees (0x408bd0), with the texture rectangle
 * `tex` moved by shift / 32 in u. Out: 4 corners xy in pixels (x mirrored about the dial when mirror is 0) and 4
 * uv pairs, in the order (x0, y0) (x1, y0) (x1, y1) (x0, y1). */
void dialNeedleQuad(const float *rect, const float *part, const float *tex, float shift, float ang, int mirror,
                    int screenW, int screenH, float *xy, float *uvOut)
{
    float cx, cy, p[4][2], uv[4][2], o[4][2], m[9], W = (float)screenW, a = (float)((double)ang - (double)90.0f);
    float rad;
    double c, s, H = (double)screenH;
    int i, j;
    cx = (float)(((double)rect[0] + (double)rect[2]) * (double)0.5f);
    cy = (float)(((double)rect[1] + (double)rect[3]) * (double)0.5f);
    p[0][0] = part[0], p[0][1] = part[1];
    p[1][0] = part[2], p[1][1] = part[1];
    p[2][0] = part[2], p[2][1] = part[3];
    p[3][0] = part[0], p[3][1] = part[3];
    uv[0][0] = tex[0], uv[0][1] = tex[1];
    uv[1][0] = tex[2], uv[1][1] = tex[1];
    uv[2][0] = tex[2], uv[2][1] = tex[3];
    uv[3][0] = tex[0], uv[3][1] = tex[3];
    for (i = 0; i < 9; i++)             /* 0x408bd0 */
        m[i] = 0.0f;
    rad = (float)((double)a * (double)0.017453292f);
    c = x87_cos((double)rad);
    m[8] = 1.0f;
    m[0] = (float)c;
    s = x87_sin((double)rad);
    m[1] = (float)-s;
    m[3] = (float)s;
    m[4] = (float)c;
    for (i = 0; i < 4; i++) {
        p[i][0] = (float)(((((double)rect[2] - (double)rect[0]) * (double)p[i][0] + (double)rect[0]) - (double)cx) *
                          (double)W);
        p[i][1] = (float)(((((double)rect[3] - (double)rect[1]) * (double)p[i][1] + (double)rect[1]) - (double)cy) *
                          H);
        for (j = 0; j < 2; j++) {
            o[i][j] = (float)(((double)0.0f + (double)m[j] * (double)p[i][0]) + (double)m[j + 3] * (double)p[i][1]);
            o[i][j] = (float)((double)m[6 + j] + (double)o[i][j]);
        }
        o[i][0] = (float)((double)W * (double)cx + (double)o[i][0]);
        o[i][1] = (float)(H * (double)cy + (double)o[i][1]);
        uv[i][0] = (float)((double)shift * (double)0.03125f + (double)uv[i][0]);
    }
    for (i = 0; i < 4; i++) {
        if (mirror)
            xy[i * 2] = o[i][0];
        else
            xy[i * 2] = (float)(((double)rect[0] + (double)rect[2]) * (double)W - (double)o[i][0]);
        xy[i * 2 + 1] = o[i][1];
        uvOut[i * 2] = uv[i][0];
        uvOut[i * 2 + 1] = uv[i][1];
    }
}
