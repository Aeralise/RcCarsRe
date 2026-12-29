/* Key-framed splines (0x40ef60 - 0x410000): created empty, keys added, evaluated by type. */
#include <math.h>
#include <string.h>
#include "rc_base.h"
#include "mem.h"
#include "spline.h"

/* @ 0x40ef60  empty spline of the given key type; NULL for an unknown type */
SPLINE *splCreate(int type, int a, int b)
{
    SPLINE *s = (SPLINE *)memCalloc(1, sizeof(SPLINE));
    if (!s)
        return NULL;
    s->a = a;
    s->b = b;
    s->type = type;
    s->count = 0;
    switch (type) {
    case 0:
        s->keySize = 0;
        break;
    case 0x111:
    case 0x211:
    case 0x511:
        s->keySize = 12;
        break;
    case 0x221:
        s->keySize = 16;
        break;
    case 0x231:
    case 0x311:
        s->keySize = 20;
        break;
    case 0x421:
        s->keySize = 32;
        break;
    case 0x431:
        s->keySize = 44;
        break;
    default:
        memFree(s);
        return NULL;
    }
    return s;
}

/* @ 0x40f040  room for count keys (the old ones are freed) */
int splAllocKeys(SPLINE *s, int count)
{
    if (!s)
        return 0;
    memFree(s->keys);
    s->keys = memCalloc((size_t)s->keySize, (size_t)count);
    if (s->keys) {
        s->count = count;
        return 1;
    }
    s->count = 0;
    return 0;
}

/* @ 0x40f010 */
void splFree(SPLINE *s)
{
    if (!s)
        return;
    memFree(s->keys);               /* the original also allows keys stored right after the struct */
    memFree(s);
}

/* @ 0x40f320 (a 0x421 / 0x431 spline: the key goes to index i, the later ones move up); -1 on failure */
int splInsertKey(SPLINE *s, int i, const void *key)
{
    void *keys;
    if (!s || !key || i < 0 || i > s->count || (s->type != 0x421 && s->type != 0x431))
        return -1;
    keys = memRealloc(s->keys, (size_t)(s->count + 1) * (size_t)s->keySize);
    if (!keys)
        return -1;
    s->keys = keys;
    if (s->count - i > 0)
        memmove((char *)keys + (size_t)(i + 1) * s->keySize, (char *)keys + (size_t)i * s->keySize,
                (size_t)(s->count - i) * s->keySize);
    memcpy((char *)keys + (size_t)i * s->keySize, key, (size_t)s->keySize);
    s->count++;
    return i;
}

/* @ 0x40f2c0 / 0x40f2f0  the in / out handle of a 0x421 (+0x10 / +0x18) or 0x431 (+0x14 / +0x20) key */
static float *keyIn(int type, char *key)
{
    unsigned k = (unsigned)type >> 4 & 0xf;
    return k == 2 ? (float *)(key + 0x10) : k == 3 ? (float *)(key + 0x14) : NULL;
}

static float *keyOut(int type, char *key)
{
    unsigned k = (unsigned)type >> 4 & 0xf;
    return k == 2 ? (float *)(key + 0x18) : k == 3 ? (float *)(key + 0x20) : NULL;
}

/* @ 0x40bb10  the root in [0, 1] of a t^3 + b t^2 + c t + d (Cardano; three real roots: the last one in
 * (-0.001, 1.001), clamped; one real root: returned as it is). x87 pow / acos of the VC6 CRT: C pow and the CRT
 * acos formula. */
static double cubicRoot01(float a, float b, float c, float d)
{
    float a3, q, p, disc, r, k, y1, y2, y3, s1, s2, u, w;
    double res, phi;
    if (fabs(a) < 0.001f)
        return 0.0;
    a3 = (float)((double)a * a * 3.0f);
    q = (float)(((double)b * b * b * 2.0 / ((double)a * a * a * 27.0f) - (double)b * c / a3 + (double)d / a) *
                0.5f);
    p = (float)(((double)a * c * 3.0f - (double)b * b) / a3 * 0.33333f);
    disc = (float)((double)q * q + (double)p * p * p);
    if (!(disc < 0.0f)) {
        double sd = sqrt((double)disc);
        float sdf = (float)sd;
        s1 = sd - q < 0.0 ? -1.0f : 1.0f;
        w = (float)fabs(sd - q);
        u = (float)(pow(w, 1.0 / 3.0) * s1);
        s2 = -(double)q - sdf < 0.0 ? -1.0f : 1.0f;
        w = (float)fabs(-(double)q - sdf);
        return pow(w, 1.0 / 3.0) * s2 + u - (double)b / ((double)a * 3.0f);
    }
    r = (float)(sqrt(-(double)p) * (q < 0.0f ? -1.0f : 1.0f));
    w = (float)sqrt(fabs((double)q * q / ((double)p * p * p)));
    phi = atan2(sqrt((1.0 + w) * (1.0 - w)), (double)w) * 0.33333334f;
    k = (float)((double)b / ((double)a * 3.0f));
    y1 = (float)(cos(phi) * r * -2.0f - k);
    y2 = (float)(cos(1.0471976f - phi) * r * 2.0 - k);
    y3 = (float)(cos(phi + 1.0471976f) * r * 2.0 - k);
    res = 0.0;
    if (y1 > -0.001 && y1 < 1.001)
        res = y1;
    if (y2 > -0.001 && y2 < 1.001)
        res = y2;
    if (y3 > -0.001 && y3 < 1.001)
        res = y3;
    if (res < 0.0)
        return 0.0;
    if (res > 1.0f)
        return 1.0f;
    return res;
}

/* @ 0x40f440  a 0x421 spline (2D Bezier keys {.., .., x, y, in, out}: y at x = t; the ends hold) */
static int evalBezier(const SPLINE *s, float t, float *out)
{
    char *keys = (char *)s->keys;
    int size = s->keySize, last = s->count - 1, i;
    float x0, x1, ox, ix, y0, y1, oy, iy, u, v;
    if (t <= *(float *)(keys + 8)) {
        *out = *(float *)(keys + 0xc);
        return 1;
    }
    if (*(float *)(keys + size * last + 8) <= t) {
        *out = *(float *)(keys + size * last + 0xc);
        return 1;
    }
    for (i = 0; i < last; i++)
        if (!(t < *(float *)(keys + size * i + 8) - 1e-06f) && !(*(float *)(keys + size * (i + 1) + 8) + 1e-06f < t))
            break;
    if (i >= last)
        return 0;
    x0 = *(float *)(keys + size * i + 8);
    x1 = *(float *)(keys + size * (i + 1) + 8);
    ox = keyOut(s->type, keys + size * i)[0];
    ix = keyIn(s->type, keys + size * (i + 1))[0];
    u = (float)cubicRoot01((float)(((double)x1 - (double)ix * 3.0f) + (double)ox * 3.0f - x0),
                           (float)(((double)ix * 3.0f - (double)ox * 6.0f) + (double)x0 * 3.0f),
                           (float)((double)ox * 3.0f - (double)x0 * 3.0f), (float)((double)x0 - t));
    y0 = *(float *)(keys + size * i + 0xc);
    y1 = *(float *)(keys + size * (i + 1) + 0xc);
    oy = keyOut(s->type, keys + size * i)[1];
    iy = keyIn(s->type, keys + size * (i + 1))[1];
    v = 1.0f - u;
    *out = (float)((double)v * v * v * y0 +
                   ((double)v * v * oy * 3.0f + ((double)y1 * u + (double)iy * v * 3.0f) * u) * u);
    return 1;
}

/* the key's x and y of the 12-byte keys {.., x, y} (0x111 / 0x211 / 0x511) */
#define KX(s, i) (((const float *)((const char *)(s)->keys + (size_t)(i) * (s)->keySize))[1])
#define KY(s, i) (((const float *)((const char *)(s)->keys + (size_t)(i) * (s)->keySize))[2])

/* @ 0x40f1e0  the segment holding t: -4 no keys, -3 before the first, -2 at or after the last, -1 none; the last
 * hit is kept (+0x18) and searched from */
static int findSegment(SPLINE *s, float t)
{
    int last = s->count - 1, i;
    if (!s->count)
        return -4;
    if (t < KX(s, 0))
        return -3;
    if (KX(s, last) <= t)
        return -2;
    if (s->unk18 < 0 || s->count <= s->unk18)
        s->unk18 = 0;
    i = s->unk18;
    if (t <= KX(s, i)) {
        for (i = 0; i < last; i++)
            if (!(KX(s, i + 1) <= t)) {
                s->unk18 = i;
                return i;
            }
        return -1;
    }
    for (; i < last; i++)
        if (t < KX(s, i + 1)) {
            s->unk18 = i;
            return i;
        }
    return -1;
}

/* @ 0x40c6d0  t wrapped into [lo, hi) */
static float wrapRange(float t, float lo, float hi)
{
    float w = hi - lo;
    double d = (double)t - lo;
    if (fabsf(w) >= 1e-6f)
        d = floor(d / w) * w;
    d = (double)t - d;
    if (d < lo)
        return lo;
    if ((double)(hi - 1e-6f) < d)
        d = hi - 1e-6f;
    return (float)d;
}

static float lerpKeys(const SPLINE *s, int i, int j, float t)
{
    double dx = (double)KX(s, j) - KX(s, i);
    if (fabs(dx) < 1e-6)
        return 0.0f;
    return (float)(((double)t - KX(s, i)) * ((double)KY(s, j) - KY(s, i)) / dx + KY(s, i));
}

/* @ 0x40fe20  a 0x211 spline (linear keys {.., x, y}); outside the keys: a = 1 extends the end segments, a = 0
 * holds the ends, otherwise t wraps round */
static float evalLinear(SPLINE *s, float t, int *flag)
{
    int i = findSegment(s, t);
    if (i == -3 || i == -2) {
        int end = i == -3 ? 0 : s->count - 1;
        if (s->a == 1) {
            *flag = 1;
            if (s->count == 1)
                return KY(s, end);
            return i == -3 ? lerpKeys(s, 0, 1, t) : lerpKeys(s, s->count - 2, s->count - 1, t);
        }
        if (s->a == 0 || s->count == 1) {
            *flag = 1;
            return KY(s, end);
        }
        t = wrapRange(t, KX(s, 0), KX(s, s->count - 1));
        i = findSegment(s, t);
        if (i == -3)
            i = 0;
        else if (i == -2)
            i = s->count - 2;
    } else if (i == -1) {
        *flag = 0;
        return 0.0f;
    }
    if (i < 0 || i >= s->count - 1) {
        *flag = 0;
        return 0.0f;
    }
    *flag = 1;
    return lerpKeys(s, i, i + 1, t);
}

/* a key's fields as floats: [1] time, [2] value, and of the 20-byte 0x311 keys [3] the in and [4] the out tangent;
 * its first dword is a flag (0x311: 1 = the segment after the key is linear) */
#define KEY(s, i) ((const float *)((const char *)(s)->keys + (size_t)(i) * (s)->keySize))

/* @ 0x40f710  a 0x111 spline (step keys {flag, time, value}): the value of the segment's first key; outside the
 * keys a = 0 / 1 (or a single key) hold the ends, otherwise t wraps round */
static double evalStep(SPLINE *s, float t, int *flag)
{
    int i = findSegment(s, t);
    if (i == -3 || i == -2) {
        if (s->a == 1 || s->a == 0 || s->count == 1) {
            *flag = 1;
            return KY(s, i == -3 ? 0 : s->count - 1);
        }
        t = wrapRange(t, KX(s, 0), KX(s, s->count - 1));
        i = findSegment(s, t);
        if (i == -3)
            i = 0;
        else if (i == -2)
            i = s->count - 2;
    } else if (i == -1) {
        *flag = 0;
        return 0.0;
    }
    if (i < 0 || i >= s->count - 1) {
        *flag = 0;
        return 0.0;
    }
    *flag = 1;
    return KY(s, i);
}

/* @ 0x40f830  a 0x311 spline (Hermite keys {flag, time, value, tangent in, tangent out}); outside the keys: a = 1
 * extends the end key along its in tangent (*flag is only set before the first key), a = 0 (or a single key) holds
 * the ends, otherwise t wraps round. The whole value is computed on the x87 stack and returned unrounded (operand
 * order from the disassembly 0x40f984 - 0x40fa50). */
static double evalHermite(SPLINE *s, float t, int *flag)
{
    const float *k0, *k1;
    double h, u, u2, u3, w, a, b, d, f;
    int i = findSegment(s, t);
    if (i == -3 || i == -2) {
        const float *e = KEY(s, i == -3 ? 0 : s->count - 1);
        if (s->a == 1) {
            if (i == -3)
                *flag = 1;
            if (s->count == 1)
                return e[2];
            return ((double)t - e[1]) * e[3] + e[2];
        }
        if (s->a == 0 || s->count == 1) {
            *flag = 1;
            return e[2];
        }
        t = wrapRange(t, KX(s, 0), KX(s, s->count - 1));
        i = findSegment(s, t);
        if (i == -3)
            i = 0;
        else if (i == -2)
            i = s->count - 2;
    } else if (i == -1) {
        *flag = 0;
        return 0.0;
    }
    if (i < 0 || i >= s->count - 1) {
        *flag = 0;
        return 0.0;
    }
    k0 = KEY(s, i);
    k1 = KEY(s, i + 1);
    *flag = 1;
    if (*(const int *)k0 == 1) {            /* a linear segment */
        h = (double)k1[1] - k0[1];
        if (fabs(h) < 1e-6f)
            return 0.0;
        return ((double)t - k0[1]) * ((double)k1[2] - k0[2]) / h + k0[2];
    }
    if (fabs((double)k0[1] - k1[1]) < 1e-6f)
        return ((double)k1[2] + k0[2]) * 0.5f;
    h = (double)k1[1] - k0[1];
    u = ((double)t - k0[1]) / h;
    u2 = u * u;
    u3 = u2 * u;
    w = (u3 + u3) - u2 * 3.0f;
    a = (u3 - (u2 + u2)) + u;
    b = a * (h * k0[4]);
    d = (w + 1.0f) * k0[2] - w * k1[2];
    f = (h * k1[3]) * (u3 - u2);
    return (d + b) + f;
}

/* @ 0x40f120  the value at t, unrounded as the original returns it in ST0 (*flag: the original's extra result).
 * Not rebuilt: the 0x511 keys (0x40fa80; in none of the game's models). */
double splEvalD(const SPLINE *s, float t, int *flag)
{
    int dummy;
    float v;
    if (!flag)
        flag = &dummy;
    *flag = 0;
    if (!s || !s->type)
        return 0.0;
    switch (s->type) {
    case 0x421:
        if (!s->count)                  /* (rebuild only: evalBezier reads the first key) */
            return 0.0;
        *flag = evalBezier(s, t, &v);
        return v;
    case 0x211:
        return evalLinear((SPLINE *)s, t, flag);       /* (it updates the segment cache) */
    case 0x111:
        return evalStep((SPLINE *)s, t, flag);
    case 0x311:
        return evalHermite((SPLINE *)s, t, flag);
    }
    return 0.0;
}

/* the value as the callers store it (fstp dword) */
float splEval(const SPLINE *s, float t, int *flag)
{
    return (float)splEvalD(s, t, flag);
}

/* @ 0x40f090  a copy of the spline with its own keys */
SPLINE *splCopy(const SPLINE *src)
{
    SPLINE *s;
    if (!src || !(s = splCreate(src->type, src->a, src->b)))
        return NULL;
    *s = *src;
    if (!(s->keys = memCalloc(1, (size_t)src->count * (size_t)src->keySize))) {
        memFree(s);
        return NULL;
    }
    memcpy(s->keys, src->keys, (size_t)src->count * (size_t)src->keySize);
    return s;
}
