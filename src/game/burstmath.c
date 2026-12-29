/* The burst manager's arithmetic leaves (include\burst.h; compared with the original in harness\bursttest.c).
 * Ported from the disassembly (scripts\disasm.py 0x4105f0 0x4108d0, 0x4108d0 0x4109c9, 0x508400 0x5086c2,
 * 0x508fe0 0x5091e6, 0x52c750 0x52c904, 0x52cd30 0x52ce92, 0x52d280 0x52d434, 0x52ddc0 0x52df9a, 0x478770
 * 0x4789de, 0x4789f0 0x478b66). Values the original keeps on the x87 stack are doubles here, the ones it stores are
 * floats (the x87 runs with 53-bit precision, as the CRT sets it). */
#include <math.h>
#include <string.h>
#include "geom.h"
#include "rbody.h"
#include "collmath.h"
#include "part.h"
#include "burst.h"

double x87_sin(double x);

#define RAND_K 3.051851e-05f        /* 0x554478 */

/* @ 0x4105f0  a random direction: each axis rand x RAND_K - 0.5, then normalised (unless it is shorter than 1e-6
 * or already of unit length) */
void vecRandomUnit(float *out, int (*rnd)(void))
{
    float v2, len;
    out[0] = (float)((double)rnd() * RAND_K - 0.5f);
    out[1] = (float)((double)rnd() * RAND_K - 0.5f);
    v2 = (float)((double)rnd() * RAND_K - 0.5f);
    out[2] = v2;
    len = (float)sqrt(((double)v2 * v2 + (double)out[1] * out[1]) + (double)out[0] * out[0]);
    if (len < 1e-06f || !(fabs((double)len - 1.0f) >= 1e-06f))
        return;
    {
        double inv = 1.0f / (double)len;
        out[0] = (float)(inv * out[0]);
        out[1] = (float)(inv * out[1]);
        out[2] = (float)(v2 * inv);
    }
}

/* @ 0x4106d0  a random direction within `span` degrees of dir: dir turned towards a random perpendicular (the
 * random direction less its part along dir) by up to span (sin of rand x span), normalised; 0 for a null dir, dir
 * itself when the perpendicular is null */
void vecRandomCone(const float *dir, float span, float *out, int (*rnd)(void))
{
    float r[3], t[3], p[3], dot, plen, len, o0, o1;
    double l, s, a0, a1, o2;
    l = sqrt(((double)dir[2] * dir[2] + (double)dir[1] * dir[1]) + (double)dir[0] * dir[0]);
    if (l < 1e-06f) {
        out[0] = out[1] = out[2] = 0.0f;
        return;
    }
    vecRandomUnit(r, rnd);
    dot = (float)(((double)r[1] * dir[1] + (double)r[2] * dir[2]) + (double)r[0] * dir[0]);
    t[0] = dot * dir[0], t[1] = dot * dir[1], t[2] = dot * dir[2];              /* 0x40f6c0 */
    p[0] = r[0] - t[0], p[1] = r[1] - t[1], p[2] = r[2] - t[2];                 /* 0x40f690 */
    l = sqrt(((double)p[2] * p[2] + (double)p[1] * p[1]) + (double)p[0] * p[0]);
    if (l <= 1e-06f) {
        out[0] = dir[0], out[1] = dir[1], out[2] = dir[2];
        return;
    }
    plen = (float)l;
    if (plen >= 1e-06f && fabs((double)plen - 1.0f) >= 1e-06f) {
        double inv = 1.0f / (double)plen;
        p[0] = (float)(inv * p[0]);
        p[1] = (float)(p[1] * inv);
        p[2] = (float)(p[2] * inv);
    }
    s = x87_sin((double)rnd() * RAND_K * span * 0.017453292f);
    a0 = (float)(p[0] * s);
    a1 = (float)(p[1] * s);
    a0 = (float)(a0 + dir[0]);
    a1 = (float)(a1 + dir[1]);
    o0 = (float)a0, o1 = (float)a1;
    o2 = s * p[2] + dir[2];
    out[0] = o0, out[1] = o1, out[2] = (float)o2;
    len = (float)sqrt((o2 * o2 + (double)o1 * o1) + (double)o0 * o0);
    if (len < 1e-06f || !(fabs((double)len - 1.0f) >= 1e-06f))
        return;
    {
        double inv = 1.0f / (double)len;
        out[0] = (float)(inv * out[0]);
        out[1] = (float)(inv * out[1]);
        out[2] = (float)(inv * out[2]);
    }
}

/* @ 0x4108d0  a direction perpendicular to n (normalised first): (0, -z, y) when |x| < 0.8, else (-y, x, 0); 0 for
 * a null n */
void vecPerpendicular(const float *n, float *out)
{
    float v[3], len;
    v[0] = n[0], v[1] = n[1], v[2] = n[2];
    len = (float)sqrt(((double)v[2] * v[2] + (double)v[1] * v[1]) + (double)v[0] * v[0]);
    if (sqrt(((double)v[2] * v[2] + (double)v[1] * v[1]) + (double)v[0] * v[0]) < 1e-06f) {
        out[0] = out[1] = out[2] = 0.0f;            /* 0x70c998 (zeros) */
        return;
    }
    if (fabs((double)len - 1.0f) >= 1e-06f) {
        double inv = 1.0f / (double)len;
        v[0] = (float)(inv * v[0]);
        v[1] = (float)(inv * v[1]);
        v[2] = (float)(inv * v[2]);
    }
    if (fabsf(v[0]) < 0.8f) {
        out[1] = -v[2];
        out[2] = v[1];
        out[0] = 0.0f;
    } else {
        out[0] = -v[1];
        out[1] = v[0];
        out[2] = 0.0f;
    }
}

/* @ 0x52df40  the burst's shot n = t / TimeShoot (truncated) and its point, n / NShoots of the way from a to b */
int burstShotPoint(const float *a, const float *b, float t, float period, int nShoots, float *out)
{
    int n = (int)((double)t / period);              /* 0x547e2c */
    double f = (double)n / nShoots, g = 1.0f - f;
    out[0] = (float)(g * a[0] + f * b[0]);
    out[1] = (float)(g * a[1] + f * b[1]);
    out[2] = (float)(g * a[2] + f * b[2]);
    return n;
}

/* @ 0x52ddc0 (before the ray 0x455890)  the aim: the car's place plus its z axis x speed (km/h, 0x50b810) x Offset
 * x 0.5, plus the shot's point; from the origin its unit direction (not normalised when shorter than 1e-6 or of
 * unit length) and the ray's length: 10 when 1.5 x the distance is under 10, else 1.5 x the distance */
void burstAim(const float *origin, const float *carPos, const float *carZ, double speedKmh, float offset,
              const float *shot, float *dir, float *len)
{
    double k = speedKmh * offset * 0.5f, a2, b2, sq, l15;
    float a0, a1, b0, b1, d[3], dl;
    a0 = (float)(carZ[0] * k + carPos[0]);
    a1 = (float)(carZ[1] * k + carPos[1]);
    a2 = carZ[2] * k + carPos[2];
    b0 = a0 + shot[0];
    b1 = a1 + shot[1];
    b2 = a2 + shot[2];
    d[0] = b0 - origin[0];
    d[1] = b1 - origin[1];
    d[2] = (float)(b2 - origin[2]);
    sq = ((double)d[1] * d[1] + (double)d[2] * d[2]) + (double)d[0] * d[0];
    l15 = sqrt(sq) * 1.5f;
    *len = l15 < 10.0f ? 10.0f : (float)l15;
    dl = (float)sqrt(sq);
    if (!(dl < 1e-06f) && !(fabs((double)dl - 1.0f) < 1e-06f)) {
        double inv = 1.0f / (double)dl;
        d[0] = (float)(inv * d[0]);
        d[1] = (float)(d[1] * inv);
        d[2] = (float)(d[2] * inv);
    }
    dir[0] = d[0], dir[1] = d[1], dir[2] = d[2];
}

/* @ 0x508fe0  the segment o + dir x len against the parallelepiped box {corner, x, y, z}: both ends into the box's
 * frame (0x4075b0, the inverse 0x40b1f0), then the unit box's ray test 0x4112e0 (2 the start is inside, 1 it
 * enters, 0 missed) */
int burstRayBox(const float *o, const float *dir, const float *box, float len)
{
    static const float unit[6] = {0.0f, 0.0f, 0.0f, 1.0f, 1.0f, 1.0f};
    float e[3], m[16], inv[16], po[3], pe[3], d1, ln, nd[3];
    double d0, d2, k;
    int i;
    e[0] = (float)((double)len * dir[0] + o[0]);
    e[1] = (float)((double)len * dir[1] + o[1]);
    e[2] = (float)((double)len * dir[2] + o[2]);
    mtxFromBasis(box, box + 3, box + 6, box + 9, m);
    mtxInverse(m, inv);
    for (i = 0; i < 3; i++) {
        float t = inv[i] * o[0];
        t = (float)(((double)t + (double)inv[4 + i] * o[1]) + (double)inv[8 + i] * o[2]);
        po[i] = inv[12 + i] + t;
    }
    for (i = 0; i < 3; i++) {
        float t = inv[i] * e[0];
        t = (float)(((double)t + (double)inv[4 + i] * e[1]) + (double)inv[8 + i] * e[2]);
        pe[i] = inv[12 + i] + t;
    }
    d0 = (double)pe[0] - po[0];
    d1 = pe[1] - po[1];
    d2 = (double)pe[2] - po[2];
    k = sqrt((d2 * d2 + (double)d1 * d1) + d0 * d0);
    ln = (float)k;
    if (k < 1e-06f)
        return 0;
    k = 1.0f / (double)ln;
    nd[0] = (float)(d0 * k);
    nd[1] = (float)(d1 * k);
    nd[2] = (float)(d2 * k);
    return rayBox(po, nd, unit, ln, NULL, NULL, NULL);
}

/* @ 0x508400 (its geometry; the debug switch 0x147d594, the hit chance and the point's copy are burst.c's)  the
 * unit direction from the hit point to the shooter, the car's box: twice its body's box about the body's centre
 * (the car's place + car data + 0x5714 .. 0x571c, not turned) with the car's axes x 4 x the half sizes (x: + 0x570c,
 * y: + 0x5710, z: + 0x5708), its corner = centre - (x + y + z) / 2; then 0x508fe0 */
int burstCarBoxHit(const float *hit, const float *origin, const float *carMatrix, const float *half, const float *off)
{
    float d1, len, dir[3], box[12], sx, sy, sz;
    double d0, d2, l, inv, a0;
    int i;
    d0 = (double)origin[0] - hit[0];
    d1 = origin[1] - hit[1];
    d2 = (double)origin[2] - hit[2];
    l = sqrt((d2 * d2 + (double)d1 * d1) + d0 * d0);
    len = (float)l;
    if (l < 1e-06f)
        return 0;
    inv = 1.0f / (double)len;
    dir[0] = (float)(d0 * inv);
    dir[1] = (float)(d1 * inv);
    dir[2] = (float)(d2 * inv);
    for (i = 0; i < 3; i++) {
        box[i] = carMatrix[12 + i] + off[i];        /* 0x40cbb0 + car data + 0x5714 */
        box[3 + i] = carMatrix[i];                  /* 0x406640 */
        box[6 + i] = carMatrix[4 + i];              /* 0x40cbd0 */
        box[9 + i] = carMatrix[8 + i];              /* 0x40cbf0 */
    }
    sx = half[1] * 4.0f, sy = half[2] * 4.0f, sz = half[0] * 4.0f;
    for (i = 0; i < 3; i++) {
        box[3 + i] = box[3 + i] * sx;
        box[6 + i] = box[6 + i] * sy;
        box[9 + i] = box[9 + i] * sz;
    }
    a0 = (double)box[0] - box[3] * 0.5f;
    box[1] = box[1] - box[4] * 0.5f;
    box[2] = box[2] - box[5] * 0.5f;
    a0 = a0 - box[6] * 0.5f;
    box[1] = box[1] - box[7] * 0.5f;
    box[2] = box[2] - box[8] * 0.5f;
    box[0] = (float)(a0 - box[9] * 0.5f);
    box[1] = box[1] - box[10] * 0.5f;
    box[2] = box[2] - box[11] * 0.5f;
    return burstRayBox(hit, dir, box, len);
}

/* @ 0x52c750 / 0x52d280  the size's growth with the particle's age (life - life left): 1 before, `scale` after
 * life x time, linear in between (0 for a zero time) */
double burstGrow(float life, float lifeLeft, float scale, float time)
{
    float age = life - lifeLeft, t = life * time;
    if (age < 0.0f)
        return 1.0f;
    if (age > t)
        return scale;
    if (fabsf(t) < 1e-06f)
        return 0.0f;
    return ((double)scale - 1.0f) * age / t + 1.0f;
}

/* @ 0x52c860 / 0x52d390  a bullet dust / burst smoke particle's step: the angle x |twist| ^ dt (0x547a70), signed
 * by the twist; the position by the velocity; the velocity x SpeedDecay */
void burstDustStep(PARTICLE *p, float dt, float decay)
{
    float a = (float)(pow(fabs(p->twist), dt) * p->angle);
    p->angle = (float)(fabs(a) * (p->twist < 0.0f ? -1.0f : 1.0f));
    p->pos[0] = (float)((double)dt * p->vel[0] + p->pos[0]);
    p->pos[1] = (float)((double)dt * p->vel[1] + p->pos[1]);
    p->pos[2] = (float)((double)dt * p->vel[2] + p->pos[2]);
    p->vel[0] = (float)((double)decay * p->vel[0]);
    p->vel[1] = (float)((double)decay * p->vel[1]);
    p->vel[2] = (float)((double)decay * p->vel[2]);
}

/* @ 0x52cd30  a bullet explode particle's step: its scale (both axes) 1 at the start, `scale` after timeScale s,
 * linear in between (0 for a zero time); the position by the velocity */
void burstExplodeStep(PARTICLE *p, float dt, float scale, float timeScale)
{
    float age = p->life - p->lifeLeft;
    double s;
    if (age < 0.0f)
        s = 1.0f;
    else if (age > timeScale)
        s = scale;
    else if (fabsf(timeScale) < 1e-06f)
        s = 0.0f;
    else
        s = ((double)scale - 1.0f) * age / timeScale + 1.0f;
    p->scaleY = (float)s;
    p->scaleX = (float)s;
    p->pos[0] = (float)((double)dt * p->vel[0] + p->pos[0]);
    p->pos[1] = (float)((double)dt * p->vel[1] + p->pos[1]);
    p->pos[2] = (float)((double)dt * p->vel[2] + p->pos[2]);
}

/* @ 0x52cde0  a bullet explode particle's alpha: 255 until life x AlphaAttenuation, then down to 0 at its life's
 * end (truncated, 0x547e2c); the colour's rgb kept */
unsigned burstExplodeAlpha(float life, float lifeLeft, float att, unsigned color)
{
    float age = life - lifeLeft, t = life * att;
    double a;
    if (age < t)
        a = 255.0f;
    else if (age > life)
        a = 0.0f;
    else {
        double d = (double)life - t;
        if (fabs(d) < 1e-06f)
            a = 0.0f;
        else
            a = 255.0f - ((double)age - t) * 255.0f / d;
    }
    return ((unsigned)(int)a & 0xff) << 24 | (color & 0xffffff);
}

/* @ 0x478770 (the slot's part)  the quad: t = dir or the normal's perpendicular, b = t x normal; the corners
 * pos + s t + s b, pos - s t + s b, pos - s t - s b, pos + s t - s b with the texture coordinates (0, 1), (0, 0),
 * (1, 0), (1, 1); the life (also the time left), the fades, alpha, texture and the draw callback */
void decalSet(DECAL *d, const float *pos, const float *normal, float size, const float *dir, int alpha, TEXTURE *tex,
              DECALCB cb, float life, float fadeIn, float fadeOut, void *cbArg)
{
    float t[3], b1, b2, st[3], b1s, b2s, msf;
    double b0, s = size, ms = -s, b0s;
    int i;
    if (dir)
        t[0] = dir[0], t[1] = dir[1], t[2] = dir[2];
    else
        vecPerpendicular(normal, t);
    b0 = (double)t[2] * normal[1] - (double)t[1] * normal[2];
    b1 = (float)((double)t[0] * normal[2] - (double)t[2] * normal[0]);
    b2 = (float)((double)t[1] * normal[0] - (double)t[0] * normal[1]);
    for (i = 0; i < 3; i++) {
        st[i] = (float)(t[i] * s);
        d->v[0].pos[i] = (float)(t[i] * s + pos[i]);
    }
    for (i = 0; i < 3; i++) {
        d->v[1].pos[i] = (float)(t[i] * ms + pos[i]);
        d->v[2].pos[i] = (float)(t[i] * ms + pos[i]);
        d->v[3].pos[i] = st[i] + pos[i];
    }
    b0s = b0 * s;
    d->v[0].pos[0] = (float)(b0s + d->v[0].pos[0]);
    b1s = (float)(b1 * s);
    d->v[0].pos[1] = (float)(b1 * s + d->v[0].pos[1]);
    b2s = (float)(b2 * s);
    d->v[0].pos[2] = (float)(b2 * s + d->v[0].pos[2]);
    d->v[1].pos[0] = (float)(b0s + d->v[1].pos[0]);
    d->v[1].pos[1] = b1s + d->v[1].pos[1];
    d->v[1].pos[2] = b2s + d->v[1].pos[2];
    d->v[2].pos[0] = (float)(ms * b0 + d->v[2].pos[0]);
    d->v[2].pos[1] = (float)(b1 * ms + d->v[2].pos[1]);
    d->v[2].pos[2] = (float)(b2 * ms + d->v[2].pos[2]);
    msf = (float)ms;
    d->v[3].pos[0] = (float)(msf * b0 + d->v[3].pos[0]);
    d->v[3].pos[1] = (float)((double)b1 * msf + d->v[3].pos[1]);
    d->v[3].pos[2] = (float)((double)b2 * msf + d->v[3].pos[2]);
    d->v[0].u = 0.0f, d->v[0].v = 1.0f;
    d->v[1].u = 0.0f, d->v[1].v = 0.0f;
    d->v[2].u = 1.0f, d->v[2].v = 0.0f;
    d->v[3].u = 1.0f, d->v[3].v = 1.0f;
    d->life = life;
    d->fadeIn = fadeIn;
    d->fadeOut = fadeOut;
    d->alpha = (unsigned char)alpha;
    d->tex = tex;
    d->cb = cb;
    d->cbArg = cbArg;
    d->timeLeft = life;
    d->used = 1;
}

/* @ 0x4789f0  a footprint's step: freed when its time is over; the alpha fades in over fadeIn, stays, and fades
 * out over the last fadeOut s (truncated, 0x547e2c) into the four corners' colours (white); the time left - dt */
int decalStep(DECAL *d, float dt)
{
    float age, q;
    double a = d->alpha, v;
    int i;
    unsigned c;
    if (d->timeLeft < 0.0f) {
        d->used = 0;                                /* 0x4789e0 */
        return 0;
    }
    age = d->life - d->timeLeft;
    if ((double)d->life - d->timeLeft < d->fadeIn) {    /* (the unrounded difference) */
        if (age < 0.0f)
            v = 0.0f;
        else if (age > d->fadeIn)
            v = a;
        else if (fabsf(d->fadeIn) < 1e-06f)
            v = 0.0f;
        else
            v = a * age / d->fadeIn;
    } else {
        q = d->life - d->fadeOut;
        if (age < q)
            v = a;
        else if (age > d->life)
            v = 0.0f;
        else {
            double dd = (double)d->life - q;
            if (fabs(dd) < 1e-06f)
                v = 0.0f;
            else
                v = -a * ((double)age - q) / dd + a;
        }
    }
    c = ((unsigned)(int)v & 0xff) << 24 | 0xffffff;
    for (i = 0; i < 4; i++)
        d->v[i].color = c;
    d->timeLeft = d->timeLeft - dt;
    return 1;
}
