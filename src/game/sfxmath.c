/* The leaf functions of the cars' effects: the tyre traces' ring helpers and point classification (0x5301b0 -
 * 0x530240, 0x52fcd0) and the trace colour of 0x52fe70; the particles' and the dust's arithmetic (0x4776e0,
 * 0x478070, 0x459ae0, 0x52e2f0, 0x52ead0, 0x52e490) follow below. Compared with the original by
 * harness\sfxtest.c where the original has them as functions of their own. */
#include <math.h>
#include "carsfx.h"
#include "part.h"
#include "cardust.h"
#include "carexh.h"
#include "carwater.h"

double x87_sin(double x);
double x87_cos(double x);
double x87_tan(double x);

/* @ 0x5301b0  the ring's next index */
int traceRingNext(int i, int cap)
{
    return (i + 1) % cap;
}

/* @ 0x530240  the ring's previous index */
int traceRingPrev(int i, int cap)
{
    if (i == 0)
        i = cap;
    return i - 1;
}

/* @ 0x5301c0  the segment after i, -1 when i is the newest (or the ring holds one segment) */
int traceNext(const TRACEHDR *h, int i)
{
    int n = traceRingNext(i, h->cap), o = h->oldest, w = h->newest;
    if (o < w) {
        if (n <= o)
            return -1;
        if (n <= w)
            return n;
        return -1;
    }
    if (o <= w)
        return -1;
    if (n <= w)
        return n;
    if (n > o)
        return n;
    return -1;
}

/* @ 0x530200  the segment before i, -1 when i is the oldest (or the ring holds one segment). (With i the newest
 * the previous index is never the newest itself, so the test "below the newest" is enough.) */
int tracePrev(const TRACEHDR *h, int i)
{
    int p = traceRingPrev(i, h->cap), o = h->oldest, w = h->newest;
    if (o < w) {
        if (p < o)
            return -1;
        if (p < w)
            return p;
        return -1;
    }
    if (o <= w)
        return -1;
    if (p < w)
        return p;
    if (p >= o)
        return p;
    return -1;
}

/* @ 0x52fcd0  a new point pt against the strip's last two points prev -> cur (maxLen 0x5764e8, maxHeight
 * 0x5764ec): 0 = cur can be moved to pt (cur lies within maxHeight of the line prev -> pt, or prev = cur), 5 = pt
 * is skipped (as far from prev as cur within 0.01 in the squares, or at prev), 4 = prev -> pt is longer than
 * maxLen, 3 = pt's projection does not pass cur, 1 = cur is off the line: 1 / 3 / 4 add a segment */
int traceClassify(const float *prev, const float *cur, const float *pt, float maxLen, float maxHeight)
{
    float d1[3], d2[3], l1, l2, px, py, ex, ey;
    double L1, dot, t, pz, ez, h2;
    d1[0] = cur[0] - prev[0];
    d1[1] = cur[1] - prev[1];
    d1[2] = cur[2] - prev[2];
    d2[0] = pt[0] - prev[0];
    d2[1] = pt[1] - prev[1];
    d2[2] = pt[2] - prev[2];
    L1 = (double)d1[2] * d1[2] + (double)d1[1] * d1[1] + (double)d1[0] * d1[0];
    l1 = (float)L1;
    if (L1 < 1e-06f)
        return 0;
    l2 = (float)((double)d2[2] * d2[2] + (double)d2[1] * d2[1] + (double)d2[0] * d2[0]);
    if (fabs((double)l1 - l2) < 0.01f)
        return 5;
    if (l2 < 1e-06f)
        return 5;
    if ((double)maxLen * maxLen < l2)
        return 4;
    dot = (double)d2[2] * d1[2] + (double)d2[1] * d1[1] + (double)d2[0] * d1[0];
    if (dot < l1)
        return 3;
    t = dot / l2;
    px = (float)(t * d2[0]);
    py = (float)(d2[1] * t);
    pz = t * d2[2];
    ex = d1[0] - px;
    ey = d1[1] - py;
    ez = d1[2] - pz;
    h2 = ez * ez + (double)ey * ey + (double)ex * ex;
    if ((double)maxHeight * maxHeight < h2)
        return 1;
    return 0;
}

/* @ 0x52fe70 (0x52ff0f .. 0x52ff74)  a segment's strength now: the full one while more than a quarter of the life
 * time is left, then falling to 0 with the time left */
double traceFade(float time, float strength, float timeLife)
{
    float q = timeLife * 0.25f;
    if (time < 0.0f)
        return 0.0;
    if (time > q)
        return strength;
    if (fabs(q) < 1e-06f)
        return 0.0;
    return (double)strength * time / q;
}

/* @ 0x52fe70 (0x52ff78 .. 0x52ffb1)  the vertex colour of a strength f: alpha = f * 255, r = g = b =
 * (1 - f) * 128 (the trace is drawn with blend mode 5, where grey 128 leaves the ground as it is) */
unsigned traceColor(double f)
{
    unsigned g = (unsigned)(int)((1.0 - f) * 128.0f) & 0xff;
    unsigned a = (unsigned)(int)(f * 255.0f);
    return ((a << 8 | g) << 8 | g) << 8 | g;
}

/* ---- the particle system ---- */

/* @ 0x4776e0 (0x4776f1 .. 0x47775d; the same code opens the dust's 0x52eff0)  the particles of a step: the whole
 * part of rate x dt; the fraction is added to the emitter's (+0x178), and when that passes 1 its whole part comes
 * too; nothing while the emitter's time (+0x174) is below 0 (the fraction still moves) */
int partEmitCount(float rate, float dt, float *frac, float timeLeft)
{
    double x = (double)rate * dt, f;
    int n = (int)x;
    f = x - n + *frac;
    *frac = (float)f;
    if (f > 1.0f) {
        int k = (int)f;
        n += k;
        *frac = (float)((double)*frac - k);
    }
    if (timeLeft < 0.0f)
        n = 0;
    return n;
}

/* @ 0x4776e0 (0x4777b0 .. 0x477811)  the place of the i-th of n new particles: from the last step's position
 * towards the present one */
void partEmitPoint(const float *prev, const float *pos, int i, int n, float *out)
{
    float d[3], nf = (float)n, px, py;
    double t, pz;
    d[0] = pos[0] - prev[0];
    d[1] = pos[1] - prev[1];
    d[2] = pos[2] - prev[2];
    t = (double)i / nf;
    px = (float)(t * d[0]);
    py = (float)(d[1] * t);
    pz = t * d[2];
    out[0] = prev[0] + px;
    out[1] = prev[1] + py;
    out[2] = (float)(prev[2] + pz);
}

/* @ 0x478070  the sub-steps of an emitter with flag 4: steps of at most 0.02 s while more than 0.001 s is left;
 * before each the position moves by (previous - present position) / dt x the step. (The emit modules put the
 * position back where they want it in every step.) */
void partSliceBegin(PARTSLICE *s, const float *prev, const float *pos, float dt)
{
    double dx = prev[0] - pos[0];
    float dy = prev[1] - pos[1], dz = prev[2] - pos[2], inv;
    s->left = dt;
    s->slice = dt < 0.02f ? dt : 0.02f;
    inv = 1.0f / dt;
    s->v[0] = (float)(dx * inv);
    s->v[1] = dy * inv;
    s->v[2] = dz * inv;
}

int partSliceNext(PARTSLICE *s, float *pos)
{
    if (!(s->left > 0.001f))
        return 0;
    pos[0] = s->v[0] * s->slice + pos[0];
    pos[1] = s->v[1] * s->slice + pos[1];
    pos[2] = s->v[2] * s->slice + pos[2];
    return 1;
}

void partSliceDone(PARTSLICE *s)
{
    double left = (double)s->left - s->slice;
    s->slice = left < 0.02f ? (float)left : 0.02f;
    s->left = (float)left;
}

/* @ 0x459ae0 (to 0x459b51)  a particle through the pass's camera: camera space (0x406680); at or behind the
 * projection's near plane (cam + 0x15c) it is marked and left out; else x and y on the near-plane window
 * (x cam + 0x158 / depth) */
int partProject(const R3D_CAMERA *cam, PARTICLE *p, float *sortDepth)
{
    double z, k;
    p->flags &= ~PF_BEHIND;
    if (p->lifeLeft < 0.0f)
        return 0;
    camPointToView(cam, p->pos, &p->sx);
    z = p->depth;
    if (z <= cam->zn) {
        p->flags |= PF_BEHIND;
        return 0;
    }
    k = cam->nearZ / z;
    p->sx = (float)(k * p->sx);
    p->sy = (float)(k * p->sy);
    *sortDepth = p->emitter->bias + p->depth;
    return 1;
}

/* @ 0x459ae0 (0x459b86 .. 0x459ba4)  the particle's alpha: the emitter's, times the share of the life left unless
 * flags2 0x200 */
void partFade(PARTICLE *p)
{
    const EMITTER *e = p->emitter;
    double f = (e->flags2 & EMF2_NO_FADE) ? 1.0 : (double)p->lifeLeft / p->life;
    p->alpha = (float)(e->alpha * f);
}

/* @ 0x459290 (0x459611 .. 0x459696)  the vertex colour: alpha, r, g, b truncated; additive emitters draw with
 * alpha 0xff and the colour times alpha / 256 */
unsigned partColor(const PARTICLE *p, int additive)
{
    unsigned r, g, b;
    if (additive) {
        double k = p->alpha * 0.00390625f;
        r = (unsigned)(int)(p->r * k);
        g = (unsigned)(int)(p->g * k) & 0xff;
        b = (unsigned)(int)(p->b * k) & 0xff;
        return ((0xffffff00u | r) << 8 | g) << 8 | b;
    }
    r = (unsigned)(int)p->r & 0xff;
    r |= (unsigned)(int)p->alpha << 8;
    g = (unsigned)(int)p->g & 0xff;
    b = (unsigned)(int)p->b & 0xff;
    return (r << 8 | g) << 8 | b;
}

/* ---- the dust ---- */

/* @ 0x52e2f0  the growth of a dust particle with its age (life - life left): 1 at the start, k after 1 s (k:
 * DynamicScale for the rear wheels, DynamicScaleForw for the front ones) */
double dustGrow(float life, float lifeLeft, float k)
{
    float age = life - lifeLeft;
    if (age < 0.0f)
        return 1.0;
    if (age > 1.0f)
        return k;
    return ((double)k - 1.0f) * age + 1.0f;
}

/* @ 0x52ead0  a dust particle's step: outside the game modes 9 / 10 a particle that was behind the camera at the
 * last projection ends (life left -1e-6); the angle x |twist| ^ dt, signed by the twist; the position by the
 * velocity; the velocity's x and z x SpeedAtt ^ dt; then the emitter's acceleration */
int dustUpdate(PARTICLE *p, const float *accel, float dt, float speedAtt, int mode)
{
    float a, sign;
    double k;
    if (mode != 9 && mode != 10 && (p->flags & PF_BEHIND)) {
        p->lifeLeft = -1e-06f;
        return 1;
    }
    a = (float)(pow(fabs(p->twist), dt) * p->angle);
    sign = p->twist < 0.0f ? -1.0f : 1.0f;
    p->angle = (float)(fabs(a) * sign);
    p->pos[0] = dt * p->vel[0] + p->pos[0];
    p->pos[1] = dt * p->vel[1] + p->pos[1];
    p->pos[2] = dt * p->vel[2] + p->pos[2];
    k = pow(speedAtt, dt);
    p->vel[0] = (float)(k * p->vel[0]);
    p->vel[2] = (float)(k * p->vel[2]);
    p->vel[0] = dt * accel[0] + p->vel[0];
    p->vel[1] = dt * accel[1] + p->vel[1];
    p->vel[2] = dt * accel[2] + p->vel[2];
    return 1;
}

/* @ 0x52e490 (0x52e54e .. 0x52e590)  a wheel in water washes the car: the dirt level falls by 350 a second */
float dustDirtWash(float dirt, float dt)
{
    dirt = (float)(dirt - dt * 350.0f);
    if (dirt < 0.0f)
        dirt = 0.0f;
    return dirt;
}

/* @ 0x52e490 (0x52e917 .. 0x52e968)  the dust raises the dirt level while it is under 3000: rate x 0.6 on a
 * level with water (0x51b7a0), else x 0.1, a second */
float dustDirtGain(float dirt, float rate, float dt, int water)
{
    double k = water ? 0.6f : 0.1f;
    if (!(dirt < 3000.0f))
        return dirt;
    return (float)(rate * k * dt + dirt);
}

/* @ 0x52e490 (0x52e8c7 .. 0x52e8d4)  the emitter's rate from the dust_int spline's value */
float dustRate(double spline, float scale)
{
    return (float)(spline * scale * 0.66667f);
}

/* ---- the exhaust smoke ---- */

/* @ 0x50be30 (the arithmetic)  the resonator end's place and direction in the world: the car-space end position
 * (CARUPG + 0x10 [engine]) and direction (+ 0x40 [engine]) through the instance's matrix m (+ 0xf8); the sums
 * are rounded to float at every step, as the original keeps them in the output */
void exhaustPoint(const float *m, const float *endPos, const float *endDir, float *outPos, float *outDir)
{
    int i;
    if (outPos)
        for (i = 0; i < 3; i++) {
            float v = m[i] * endPos[0];
            v = endPos[1] * m[4 + i] + v;
            v = endPos[2] * m[8 + i] + v;
            outPos[i] = m[12 + i] + v;
        }
    if (outDir)
        for (i = 0; i < 3; i++) {
            float v = m[i] * endDir[0];
            v = m[4 + i] * endDir[1] + v;
            outDir[i] = m[8 + i] * endDir[2] + v;
        }
}

/* @ 0x5304a0 (the size)  the growth of an exhaust particle with its age: 1 at the start, DynamicScale after 1 s,
 * not clamped (the divisor is the constant 1.0 at 0x5543c0) */
double exhaustGrow(float life, float lifeLeft, float k)
{
    return ((double)life - lifeLeft) * ((double)k - 1.0f) + 1.0f;
}

/* @ 0x5304a0 (the colour)  a burst's particle (flag 0x10) is drawn with the alpha ExplodeAlpha x 255 */
unsigned exhaustAlpha(unsigned color, float explodeAlpha)
{
    return ((unsigned)(int)(explodeAlpha * 255.0f) & 0xff) << 24 | (color & 0xffffff);
}

/* @ 0x530970  an exhaust particle's step: as the dust's (0x52ead0), but a particle that was behind the camera
 * ends with life left -1 and the result 0 */
int exhaustUpdate(PARTICLE *p, const float *accel, float dt, float speedAtt, int mode)
{
    if (mode != 9 && mode != 10 && (p->flags & PF_BEHIND)) {
        p->lifeLeft = -1.0f;
        return 0;
    }
    return dustUpdate(p, accel, dt, speedAtt, 9);
}

/* @ 0x530530 (0x530779 .. 0x530803)  the smoke's grey level: during the burst it falls by 512 a second to
 * ExplodeColor x 255, else it rises by 256 a second to 255 */
float exhaustGrey(float grey, float dt, int burst, float explodeColor)
{
    if (burst) {
        float target = explodeColor * 255.0f, v;
        if (!(grey > target))
            return grey;
        v = (float)(grey - dt * 512.0f);
        return target > v ? target : v;
    }
    if (grey < 255.0f) {
        float v = (float)(dt * 256.0f + grey);
        return 255.0f < v ? 255.0f : v;
    }
    return grey;
}

/* ---- the dirt on the body ---- */

/* @ 0x531d90 (0x531df1 .. 0x531ef9)  the dirt textures for a level: the level is cut at 2999; with count
 * textures (>= 1) the index is ftol((count - 1) x level / 3000) and the blend towards the next one the rest of
 * the step, (level - index x 3000 / (count - 1)) / (3000 / (count - 1)), kept in 0 .. 1 (with one texture the
 * division by 0 gives a NaN, which the first comparison turns into 0). A forced index (the console's dt0 .. dt5)
 * is cut at count - 1 and has blend 0; when it is the last one, the index before it with blend 1. */
int dirtIndex(float level, int count, int forced, int forcedIdx, float *blend)
{
    double d = level, n1, t;
    float b;
    int idx;
    if (!(level < 2999.0f))
        d = 2999.0f;
    if (forced) {
        idx = count - 1;
        if (forcedIdx < idx)
            idx = forcedIdx;
        *blend = 0.0f;
        if (idx + 1 >= count) {
            idx--;
            *blend = 1.0f;
        }
        return idx;
    }
    n1 = (double)(count - 1);
    idx = (int)(n1 * d * 0.00033333333f);
    t = (d - (double)idx * 3000.0f / n1) / (3000.0f / n1);
    b = (float)t;
    if (b < 0.0f || b != b)
        b = 0.0f;
    else if (b > 1.0f)
        b = 1.0f;
    *blend = b;
    return idx;
}

/* @ 0x507f30 (0x507f68 .. 0x507f96)  the texture factor of the dirt pass (car data + 0x5ce0): 255 less the low
 * byte of ftol(blend x 255), as a float */
float dirtFactor(float blend)
{
    return (float)(unsigned char)(0xff - (unsigned char)(int)(blend * 255.0f));
}

/* ---- the car's water effects: the spray (0x5280e0 - 0x528b30) ---- */

#define RAND_K 3.051851e-05f        /* 0x554478: rand() to 0 .. 1 */
#define DEG 0.017453292f            /* 0x5543a4 */

/* 2 rand - 1, unrounded (fild, fmul 0x554478, fadd st0, fsub 1.0) */
static double rnd11(int r)
{
    double v = (double)r * RAND_K;
    return v + v - 1.0f;
}

/* @ 0x50b810 (the arithmetic)  a car's speed in km/h from its velocity (car data + 0x58e0), unrounded (ST0) */
double sfxSpeedKmh(const float *v)
{
    return sqrt((double)v[2] * v[2] + (double)v[1] * v[1] + (double)v[0] * v[0]) * 3.6f;
}

/* @ 0x528b30  half of a wheel's chord at the water's surface: sqrt(r^2 - depth^2), 0 when the centre is r or more
 * from the surface (unrounded, in ST0) */
double sprayChord(float depth, float r)
{
    double a = fabs((double)depth);
    if (!(a < r))
        return 0.0;
    return sqrt((double)r * r - a * a);
}

/* @ 0x5280e0 (0x528155 .. 0x5281be)  the emit module's tests after the record said "in water" (u->depth is set):
 * nothing when the centre is further than the radius from the surface; the chord (u + 0x34); nothing unless the
 * car is faster than 15 km/h (speed: 0x50b810's unrounded result) */
int sprayGate(SPRAYUSER *u, float radius, double speed)
{
    if (fabs((double)u->depth) > radius)
        return 0;
    u->chord = (float)sprayChord(u->depth, radius);
    if (!(fabs(speed) > 15.0f))
        return 0;
    return 1;
}

/* @ 0x5280e0 (0x5281e0 .. 0x528226)  the rate: the spline wspr_int's value at the speed (not below 0) x (4 x
 * chord) / (2 x radius) */
float sprayRate(double spline, float chord, float radius)
{
    float rate = (float)spline;
    double c;
    if (spline < 0.0)
        rate = 0.0f;
    c = (double)chord + chord;
    c = c + c;
    return (float)(c / ((double)radius + radius) * rate);
}

/* @ 0x5280e0 (0x528229 .. 0x528362)  the spray's frame: the normal is the constant up vector (0x55e9a0); dir = the
 * car's z axis less its part along the normal (0x40f6c0), normalised (not when shorter than 1e-6 or of length 1);
 * side = dir x normal, turned over for the even records */
void sprayFrame(SPRAYUSER *u, const float *z)
{
    float *n = u->normal, *d = u->dir, *s = u->side, dot, t[3], len;
    n[0] = 0.0f, n[1] = 1.0f, n[2] = 0.0f;
    dot = (float)((double)z[2] * n[2] + (double)z[1] * n[1] + (double)z[0] * n[0]);
    t[0] = (float)((double)dot * n[0]);
    t[1] = (float)((double)dot * n[1]);
    t[2] = (float)((double)dot * n[2]);
    d[0] = z[0] - t[0];
    d[1] = z[1] - t[1];
    d[2] = z[2] - t[2];
    len = (float)sqrt((double)d[2] * d[2] + (double)d[1] * d[1] + (double)d[0] * d[0]);
    if (!(len < 1e-06f) && !(fabs((double)len - 1.0f) < 1e-06f)) {
        double k = 1.0f / (double)len;
        d[0] = (float)(k * d[0]);
        d[1] = (float)(k * d[1]);
        d[2] = (float)(k * d[2]);
    }
    s[0] = (float)((double)d[2] * n[1] - (double)n[2] * d[1]);
    s[1] = (float)((double)n[2] * d[0] - (double)d[2] * n[0]);
    s[2] = (float)((double)n[0] * d[1] - (double)d[0] * n[1]);
    if (!(u->rec & 1)) {
        s[0] = -s[0];
        s[1] = -s[1];
        s[2] = -s[2];
    }
}

/* @ 0x528390 (message 5)  a new spray particle. rnd: rand() (0x54826e), called in the original's order (the
 * angle, the 50 % draw 0x40c4c0(50), the place along the chord, the incidence angle, the speed - the last one
 * only when the velocity is not shorter than 1e-6). ext: the particle's extra bytes (+ 0x70).
 * A random angle 0 .. 180; with the 50 % draw the side and the direction are turned over and the life (set by the
 * life module before) is cut to a third. The base point: the emitter's place + (2 rand - 1) x chord along the
 * direction + ShiftX along the side. The velocity: that step along the direction + the throw: h = chord /
 * tan(AngleSpan), up h sin(a) along the normal and - h cos(a) along the side, a = AngleIncidence +- its Disp;
 * normalised and x (VelLen +- VelLenDisp). The shake axis (ext + 0xc) is the direction; the particle starts at the
 * base point. */
void sprayParticle(PARTICLE *p, float *ext, const SPRAYUSER *u, const float *epos, const SPRAYSET *s,
                   int (*rnd)(void))
{
    float a[3], n[3], d[3], c, v1[3], v2[2], h, up, len;
    double r1, ang, side, v2z;
    int i;
    p->angle = (float)((double)rnd() * RAND_K * 180.0f);
    for (i = 0; i < 3; i++) {
        a[i] = u->side[i];
        n[i] = u->normal[i];
        d[i] = u->dir[i];
    }
    c = u->chord < 1e-06f ? 1e-06f : u->chord;
    if ((double)rnd() * RAND_K * 100.0f < 50.0f) {
        for (i = 0; i < 3; i++) {
            a[i] = -a[i];
            d[i] = -d[i];
        }
        p->life = (float)((double)p->life * 0.33333334f);
    }
    r1 = rnd11(rnd()) * c;
    v1[0] = (float)(r1 * d[0]);
    v1[1] = (float)((double)d[1] * r1);
    v1[2] = (float)((double)d[2] * r1);
    ang = (rnd11(rnd()) * s->angIncDisp + s->angInc) * DEG;
    h = (float)((double)c / x87_tan((double)s->angSpan * DEG));
    up = (float)(x87_sin(ang) * h);
    side = -(x87_cos(ang) * h);
    v2[0] = (float)((double)n[0] * up + side * a[0]);
    v2[1] = (float)((double)n[1] * up + (double)a[1] * side);
    v2z = (double)n[2] * up + (double)a[2] * side;
    for (i = 0; i < 3; i++)
        ext[i] = (float)((double)v1[i] + epos[i]);
    for (i = 0; i < 3; i++)
        ext[i] = (float)((double)a[i] * s->shiftX + ext[i]);
    p->vel[0] = (float)((double)v2[0] + v1[0]);
    p->vel[1] = (float)((double)v2[1] + v1[1]);
    p->vel[2] = (float)(v2z + v1[2]);
    len = (float)sqrt((double)p->vel[2] * p->vel[2] + (double)p->vel[1] * p->vel[1] +
                      (double)p->vel[0] * p->vel[0]);
    if (!(len < 1e-06f)) {
        double vl;
        if (!(fabs((double)len - 1.0f) < 1e-06f)) {
            double k = 1.0f / (double)len;
            p->vel[0] = (float)(k * p->vel[0]);
            p->vel[1] = (float)(k * p->vel[1]);
            p->vel[2] = (float)(k * p->vel[2]);
        }
        vl = rnd11(rnd()) * s->velLenDisp + s->velLen;
        p->vel[0] = (float)(vl * p->vel[0]);
        p->vel[1] = (float)(vl * p->vel[1]);
        p->vel[2] = (float)(vl * p->vel[2]);
    }
    ext[3] = d[0], ext[4] = d[1], ext[5] = d[2];
    p->pos[0] = ext[0], p->pos[1] = ext[1], p->pos[2] = ext[2];
}

/* @ 0x5288f0  a spray particle's step (rnd: rand(), called once unless the particle is left alone or ends). A
 * preset particle (flag 8) is left alone; outside the game modes 9 / 10 a particle that was behind the camera ends (life left -1e-6, result 0). The
 * scale grows from 1 to Scale over TimeScale seconds of age. The base point moves by the particle's velocity and
 * by SpeedDecay x the car's velocity along the spray's present direction (dir: the emitter's user data + 0xc);
 * the particle sits at the base point + (2 rand - 1) x OscillationLen along its own axis; a velocity whose x / z
 * part is under 0.05 loses that part. (The velocity is not changed otherwise: no gravity.) */
int sprayUpdate(PARTICLE *p, float *ext, const float *dir, const float *carVel, float dt, const SPRAYSET *s,
                int (*rnd)(void), int mode)
{
    float age, sc, t0, t1;
    double dot, t2, r;
    if (p->flags & PF_PRESET)
        return 1;
    if (mode != 9 && mode != 10 && (p->flags & PF_BEHIND)) {
        p->lifeLeft = -1e-06f;
        return 0;
    }
    age = p->life - p->lifeLeft;
    if ((double)p->life - p->lifeLeft < 0.0)
        sc = 1.0f;
    else if (age > s->timeScale)
        sc = s->scale;
    else if (fabs((double)s->timeScale) < 1e-06f)
        sc = 0.0f;
    else
        sc = (float)(((double)s->scale - 1.0f) * age / s->timeScale + 1.0f);
    p->scaleY = sc;
    p->scaleX = sc;
    ext[0] = (float)((double)dt * p->vel[0] + ext[0]);
    ext[1] = (float)((double)dt * p->vel[1] + ext[1]);
    ext[2] = (float)((double)dt * p->vel[2] + ext[2]);
    dot = (double)s->speedDecay * carVel[2] * dir[2] + (double)s->speedDecay * carVel[1] * dir[1] +
          (double)s->speedDecay * carVel[0] * dir[0];
    t0 = (float)(dot * dir[0]);
    t1 = (float)(dot * dir[1]);
    t2 = dot * dir[2];
    ext[0] = (float)((double)t0 * dt + ext[0]);
    ext[1] = (float)((double)t1 * dt + ext[1]);
    ext[2] = (float)(t2 * dt + ext[2]);
    r = rnd11(rnd()) * s->oscLen;
    p->pos[0] = (float)(r * ext[3] + ext[0]);
    p->pos[1] = (float)(r * ext[4] + ext[1]);
    p->pos[2] = (float)(r * ext[5] + ext[2]);
    if (sqrt((double)p->vel[2] * p->vel[2] + (double)p->vel[0] * p->vel[0]) < 0.05f) {
        p->vel[0] = 0.0f;
        p->vel[2] = 0.0f;
    }
    return 1;
}

/* ---- the wake (0x529040, 0x529ab0, 0x529b10) ---- */

/* @ 0x529040 (.. 0x529168)  a wake record's tests. *depth becomes the centre's depth under the surface (the
 * record's depth x -1). Active while the record is in water, the centre is nearer than the radius to the surface
 * and the car is not slower than 1 km/h; then + 0 = the body's velocity at the point . the car's z axis > -1e-6
 * (the car moves forwards). 0: not active (the record's flag is cleared). */
int wakeGate(WAKEREC *rec, int in, float *depth, float radius, double speed, const float *vel, const float *zAxis)
{
    double d;
    rec->active = in;
    if (!in)
        return 0;
    d = (double)*depth * -1.0f;
    *depth = (float)d;
    if (d < 0.0)
        d = -d;
    rec->active = d < radius;
    if (!rec->active)
        return 0;
    if (speed < 1.0f) {
        rec->active = 0;
        return 0;
    }
    rec->fwd = (double)vel[2] * zAxis[2] + (double)vel[1] * zAxis[1] + (double)vel[0] * zAxis[0] > -1e-06f;
    return 1;
}

/* @ 0x529040 (0x529170 .. 0x529206)  a record that was not active before: the offset 0, the two v lengths random
 * between AnimDUVMin and Max (rnd: the two rand() values), their directions + 1 and - 1 */
void wakeStart(WAKEREC *rec, const WAKESET *s, const int *rnd)
{
    rec->scroll = 0.0f;
    rec->aSign = 1;
    rec->bSign = -1;
    rec->a = (float)(rnd11(rnd[0]) * (((double)s->duvMax - s->duvMin) * 0.5f) +
                     ((double)s->duvMax + s->duvMin) * 0.5f);
    rec->b = (float)(rnd11(rnd[1]) * (((double)s->duvMax - s->duvMin) * 0.5f) +
                     ((double)s->duvMax + s->duvMin) * 0.5f);
}

/* @ 0x529ab0  a v length kept between AnimDUVMin and Max: reflected at the ends, its direction turned */
void wakeBounce(float *x, int *sign, const WAKESET *s)
{
    if (*x > s->duvMax) {
        *x = (float)((double)s->duvMax - ((double)*x - s->duvMax));
        *sign = -1;
    } else if (*x < s->duvMin) {
        *x = (float)(((double)s->duvMin - *x) + s->duvMin);
        *sign = 1;
    }
}

/* @ 0x529040 (0x529209 ..)  an active wake record's quad. d: the centre's depth under the surface (wakeGate),
 * speed: km/h, pos / normal / waterY: the water record's, xAxis / zAxis: the car's matrix rows 0 and 2.
 *  - size factor: 0.25 + 0.025 x speed (0.25 below 0, 1 above 30 km/h);
 *  - alpha factor by |d| against the radius: 1 under 0.75 r, falling to (1 - k) at r: k = 0.9 for a wheel whose
 *    centre is over the water, 0.6 for one under it; recIdx == -1 (the "body" branch: no caller passes it, the
 *    body's record comes with its index nWheels) has 0.6 over / 1 under and its own sizes;
 *  - the quad: the front edge Z1 x factor ahead along the car's z axis, X1 to both sides along its x axis, the
 *    back edge Z2 x factor behind, X2 wide; moving forwards Z1 / X1 are ForwZ / ForwX and Z2 / X2 BackZ / BackX,
 *    backwards the other way round and the two edges change places (0x529b10); + the record's point, y = the
 *    water's height, + 0.01 (0.05) along the water's normal;
 *  - u 0 .. 1 across; v = the offset -+ factor x length / 2 (the two sides have their own lengths);
 *  - the front vertices' alpha ForwA x alpha factor, the back ones' BackA x alpha factor, colour white;
 *  - the offset runs by the spline wtr_text(speed) x 0.01 x dt (down, wrapping below 1 by + 100, when forwards;
 *    up, wrapping above 100, backwards); the lengths change by AnimDUVSpeed x dt x 0.75 / 1.25 and bounce between
 *    the limits (0x529ab0). */
void wakeQuad(WAKEREC *rec, int recIdx, float d, float radius, float speed, const float *pos, const float *normal,
              float waterY, const float *xAxis, const float *zAxis, int hasSpline, double spline, float dt,
              const WAKESET *s)
{
    WATERVERT *v = rec->v;
    float sf, af, a, lo, hi, kf, Z1, Z2, X1, X2, z2, zx0, zx1, nX1, nX2, nz2, o0, o1, hB, off;
    double z1, zz2, o0d, o1d, o2, hA, sc, t;
    int i, body = recIdx == -1;
    if (speed < 0.0f)
        sf = 0.25f;
    else if (speed > 30.0f)
        sf = 1.0f;
    else
        sf = (float)((double)speed * 0.025f + 0.25f);
    a = (float)fabs((double)d);
    lo = (float)((double)radius * 0.75f);
    if (d < 0.0f) {
        hi = body ? 0.4f : 0.1f;
        kf = body ? 0.6f : 0.9f;
    } else {
        hi = body ? 0.0f : 0.4f;
        kf = body ? 1.0f : 0.6f;
    }
    if (a < lo)
        af = 1.0f;
    else if (a > radius)
        af = hi;
    else {
        t = (double)radius - lo;
        if (fabs(t) < 1e-06f)
            af = 0.0f;
        else
            af = (float)(1.0f - ((double)a - lo) * kf / t);
    }
    if (body) {
        Z1 = rec->fwd ? s->forwZBody : s->backZBody;
        Z2 = rec->fwd ? s->backZBody : s->forwZBody;
        X1 = rec->fwd ? s->forwXBody : s->backXBody;
        X2 = rec->fwd ? s->backXBody : s->forwXBody;
    } else {
        Z1 = rec->fwd ? s->forwZ : s->backZ;
        Z2 = rec->fwd ? s->backZ : s->forwZ;
        X1 = rec->fwd ? s->forwX : s->backX;
        X2 = rec->fwd ? s->backX : s->forwX;
    }
    z1 = (double)Z1 * sf;
    z2 = (float)((double)Z2 * sf);
    zx0 = (float)((double)zAxis[0] * z1);
    v[0].pos[0] = (float)((double)xAxis[0] * X1 + zx0);
    zx1 = (float)((double)zAxis[1] * z1);
    v[0].pos[1] = (float)((double)xAxis[1] * X1 + zx1);
    zz2 = z1 * zAxis[2];
    v[0].pos[2] = (float)((double)xAxis[2] * X1 + zz2);
    nX1 = -X1;
    v[1].pos[0] = (float)((double)xAxis[0] * nX1 + zx0);
    v[1].pos[1] = (float)((double)xAxis[1] * nX1 + zx1);
    v[1].pos[2] = (float)((double)xAxis[2] * nX1 + zz2);
    nX2 = -X2;
    nz2 = -z2;
    v[2].pos[0] = (float)((double)xAxis[0] * nX2 + (double)nz2 * zAxis[0]);
    v[2].pos[1] = (float)((double)zAxis[1] * nz2 + (double)xAxis[1] * nX2);
    v[2].pos[2] = (float)((double)zAxis[2] * nz2 + (double)xAxis[2] * nX2);
    v[3].pos[0] = (float)((double)nz2 * zAxis[0] + (double)xAxis[0] * X2);
    v[3].pos[1] = (float)((double)zAxis[1] * nz2 + (double)xAxis[1] * X2);
    v[3].pos[2] = (float)((double)zAxis[2] * nz2 + (double)xAxis[2] * X2);
    for (i = 0; i < 4; i++) {
        v[i].pos[0] = (float)((double)pos[0] + v[i].pos[0]);
        v[i].pos[1] = (float)((double)pos[1] + v[i].pos[1]);
        v[i].pos[2] = (float)((double)pos[2] + v[i].pos[2]);
    }
    for (i = 0; i < 4; i++)
        v[i].pos[1] = waterY;
    off = body ? 0.05f : 0.01f;
    o0d = (double)normal[0] * off;
    o0 = (float)o0d;
    v[0].pos[0] = (float)(o0d + v[0].pos[0]);
    o1d = (double)normal[1] * off;
    o1 = (float)o1d;
    v[0].pos[1] = (float)(o1d + v[0].pos[1]);
    o2 = (double)off * normal[2];
    v[0].pos[2] = (float)(o2 + v[0].pos[2]);
    for (i = 1; i < 4; i++) {
        v[i].pos[0] = (float)((double)o0 + v[i].pos[0]);
        v[i].pos[1] = (float)((double)o1 + v[i].pos[1]);
        v[i].pos[2] = (float)(o2 + v[i].pos[2]);
    }
    if (!rec->fwd) {                /* 0x529b10: the front and the back edge change places */
        for (i = 0; i < 3; i++) {
            float w = v[0].pos[i];
            v[0].pos[i] = v[2].pos[i];
            v[2].pos[i] = w;
            w = v[1].pos[i];
            v[1].pos[i] = v[3].pos[i];
            v[3].pos[i] = w;
        }
    }
    hA = (double)sf * rec->a * 0.5f;
    v[0].u0 = 0.0f;
    v[1].u0 = 1.0f;
    v[2].u0 = 1.0f;
    v[3].u0 = 0.0f;
    v[0].v0 = (float)((double)rec->scroll - hA);
    hB = (float)((double)sf * rec->b * 0.5f);
    v[1].v0 = (float)((double)rec->scroll - hB);
    v[2].v0 = (float)(hA + rec->scroll);
    v[3].v0 = (float)((double)hB + rec->scroll);
    v[0].color = ((unsigned)(int)((double)s->forwA * af) & 0xff) << 24 | 0xffffff;
    v[1].color = v[0].color;
    v[2].color = ((unsigned)(int)((double)s->backA * af) & 0xff) << 24 | 0xffffff;
    v[3].color = v[2].color;
    sc = hasSpline ? spline * 0.01f : 0.0;
    sc = sc * dt;
    if (rec->fwd) {
        t = (double)rec->scroll - sc;
        rec->scroll = (float)t;
        if (t < 1.0f)
            rec->scroll = (float)(t + 100.0f);
    } else {
        t = sc + rec->scroll;
        rec->scroll = (float)t;
        if (t > 100.0f)
            rec->scroll = (float)(t - 100.0f);
    }
    rec->a = (float)((double)(rec->aSign < 0 ? -1.0f : 1.0f) * s->duvSpeed * dt * 0.75f + rec->a);
    rec->b = (float)((double)(rec->bSign < 0 ? -1.0f : 1.0f) * s->duvSpeed * dt * 1.25f + rec->b);
    wakeBounce(&rec->a, &rec->aSign, s);
    wakeBounce(&rec->b, &rec->bSign, s);
}

/* ---- the waterline (0x526450, 0x526be0) ---- */

/* @ 0x526be0  hi below x0, lo above x1, between them lo + (hi - lo) x sqrt(1 - t^2), t = (x - x0) / (x1 - x0)
 * (unrounded). Called with (1, 0, 0, radius, |depth|): the wheel's chord at the surface over its diameter. */
double wlineChord(float hi, float lo, float x0, float x1, float x)
{
    double t;
    if (x < x0)
        return hi;
    if (x > x1)
        return lo;
    t = ((double)x - x0) / ((double)x1 - x0);
    return sqrt(1.0f - t * t) * ((double)hi - lo) + lo;
}

/* @ 0x526450  a waterline record's step, after its water record was read (in, depth, radius, pos, normal,
 * waterY). body: the record of the body's lower half (index nWheels + 1): dir = the car's z axis, aux = its y
 * axis; else a wheel: dir = its rolling direction, aux = its axle (0x4efb20's two vectors), width = the tyres'
 * width (0x50bca0). 0: not active.
 *  - active while in water with |depth| < radius; a record that was not active starts with offset and timer 0;
 *  - alpha factor: the body 1 - |depth| / radius; a wheel 1 up to 0.3 r, falling to 0 at r;
 *  - half sizes: the body ForwZBody along dir, ForwXBody across; a wheel ForwZ x sqrt(1 - (|depth| / r)^2) (its
 *    chord at the surface) and ForwX x the tyre width;
 *  - across = dir x the water's normal, normalised; corners + across + dir, - across + dir, - across - dir,
 *    + across - dir;
 *  - the centre: where the line from the record's point along "down" (the body: the car's y axis; a wheel: dir x
 *    axle) meets the water's height; when that is further than the radius from the point the record goes off;
 *    (a "down" with |y| < 1e-6: the centre is the origin, as the original); + NormalOffset along the normal;
 *  - uv: u 0 .. 1 (0 .. 4 for the body), v the offset .. offset + 1 (4); alpha ForwA x alpha factor, white;
 *  - every AnimDelay seconds the offset steps back by 5 x dt (wrapping below 0 by + 100). */
int wlineUpdate(WLINEREC *rec, int body, int in, float depth, float radius, const float *pos, const float *normal,
                float waterY, const float *dir, const float *aux, float width, float dt, const WLINESET *s)
{
    WATERVERT *v = rec->v;
    float a, af, zl, xw, y[3], S1, S2, len, sx0, sx1, sx2, zf1, zf2, c[3], us, nxw, nzl;
    double s0, s2d, lenD, zf0, sx0d, t;
    unsigned color;
    int was = rec->active, i;
    rec->active = in;
    if (!in)
        return 0;
    a = (float)fabs((double)depth);
    rec->active = a < radius;
    if (!rec->active)
        return 0;
    if (!was) {
        rec->voff = 0.0f;
        rec->timer = 0.0f;
    }
    if (body) {
        if (a < 0.0f)
            af = 1.0f;
        else if (a > radius)
            af = 0.0f;
        else if (fabs((double)radius) < 1e-06f)
            af = 0.0f;
        else
            af = (float)(1.0f - (double)a / radius);
        y[0] = aux[0], y[1] = aux[1], y[2] = aux[2];
        zl = s->forwZBody;
        xw = s->forwXBody;
    } else {
        float cf = (float)wlineChord(1.0f, 0.0f, 0.0f, radius, a), lo = (float)((double)radius * 0.3f);
        if (a < lo)
            af = 1.0f;
        else if (a > radius)
            af = 0.0f;
        else {
            t = (double)radius - lo;
            if (fabs(t) < 1e-06f)
                af = 0.0f;
            else
                af = (float)(1.0f - ((double)a - lo) / t);
        }
        y[0] = (float)((double)aux[2] * dir[1] - (double)aux[1] * dir[2]);
        y[1] = (float)((double)dir[2] * aux[0] - (double)aux[2] * dir[0]);
        y[2] = (float)((double)aux[1] * dir[0] - (double)dir[1] * aux[0]);
        zl = (float)((double)s->forwZ * cf);
        xw = (float)((double)width * s->forwX);
    }
    s0 = (double)normal[2] * dir[1] - (double)normal[1] * dir[2];
    S1 = (float)((double)dir[2] * normal[0] - (double)normal[2] * dir[0]);
    s2d = (double)normal[1] * dir[0] - (double)dir[1] * normal[0];
    S2 = (float)s2d;
    lenD = sqrt(s2d * S2 + (double)S1 * S1 + s0 * s0);
    len = (float)lenD;
    if (!(lenD < 1e-06f) && !(fabs((double)len - 1.0f) < 1e-06f)) {
        double k = 1.0f / (double)len;
        s0 = s0 * k;
        S1 = (float)((double)S1 * k);
        S2 = (float)((double)S2 * k);
    }
    zf0 = (double)dir[0] * zl;
    sx0d = s0 * xw;
    sx0 = (float)sx0d;
    v[0].pos[0] = (float)(sx0d + zf0);
    sx1 = (float)((double)S1 * xw);
    zf1 = (float)((double)dir[1] * zl);
    v[0].pos[1] = (float)((double)sx1 + zf1);
    sx2 = (float)((double)S2 * xw);
    zf2 = (float)((double)dir[2] * zl);
    v[0].pos[2] = (float)((double)sx2 + zf2);
    nxw = -xw;
    v[1].pos[0] = (float)((double)nxw * s0 + zf0);
    v[1].pos[1] = (float)((double)S1 * nxw + zf1);
    v[1].pos[2] = (float)((double)S2 * nxw + zf2);
    nzl = -zl;
    v[2].pos[0] = (float)((double)nzl * dir[0] + (double)nxw * s0);
    v[2].pos[1] = (float)((double)S1 * nxw + (double)dir[1] * nzl);
    v[2].pos[2] = (float)((double)S2 * nxw + (double)dir[2] * nzl);
    v[3].pos[0] = (float)((double)nzl * dir[0] + sx0);
    v[3].pos[1] = (float)((double)dir[1] * nzl + sx1);
    v[3].pos[2] = (float)((double)dir[2] * nzl + sx2);
    if (fabs((double)y[1]) < 1e-06f) {
        c[0] = c[1] = c[2] = 0.0f;                 /* 0x70c998 */
    } else {
        double d0, d1, d2;
        t = ((double)waterY - pos[1]) / y[1];
        c[0] = (float)((double)y[0] * t + pos[0]);
        c[1] = (float)(t * y[1] + pos[1]);
        c[2] = (float)((double)y[2] * t + pos[2]);
        d0 = (double)pos[0] - c[0];
        d1 = (double)pos[1] - c[1];
        d2 = (double)pos[2] - c[2];
        if (sqrt(d2 * d2 + d1 * d1 + d0 * d0) > radius) {
            rec->active = 0;
            return 0;
        }
    }
    for (i = 0; i < 4; i++) {
        v[i].pos[0] = (float)((double)c[0] + v[i].pos[0]);
        v[i].pos[1] = (float)((double)c[1] + v[i].pos[1]);
        v[i].pos[2] = (float)((double)c[2] + v[i].pos[2]);
        v[i].pos[0] = (float)((double)normal[0] * s->normalOffset + v[i].pos[0]);
        v[i].pos[1] = (float)((double)normal[1] * s->normalOffset + v[i].pos[1]);
        v[i].pos[2] = (float)((double)normal[2] * s->normalOffset + v[i].pos[2]);
    }
    us = body ? 4.0f : 1.0f;
    v[1].u0 = us;
    v[2].u0 = us;
    v[0].u0 = 0.0f;
    v[0].v0 = rec->voff;
    v[1].v0 = rec->voff;
    v[3].u0 = 0.0f;
    v[2].v0 = (float)((double)us + rec->voff);
    v[3].v0 = v[2].v0;
    color = ((unsigned)(int)((double)s->forwA * af) & 0xff) << 24 | 0xffffff;
    for (i = 0; i < 4; i++)
        v[i].color = color;
    t = (double)dt + rec->timer;
    rec->timer = (float)t;
    if (t > s->animDelay) {
        rec->timer = 0.0f;
        t = (double)rec->voff - (double)dt * 5.0f;
        rec->voff = (float)t;
        if (t < 0.0)
            rec->voff = (float)(t + 100.0f);
    }
    return 1;
}
