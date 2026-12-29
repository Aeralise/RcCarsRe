/* The network objects' pure parts (RCCARS.exe 0x4ec400 .. 0x4ec710, 0x4ec7d0, 0x4ec9b0, 0x4ecb10, 0x4ed5f0,
 * 0x4ed770), read from the decompiles; bit-exact against the original in harness\nettest.c. The component that uses
 * them is src\net\netobj.c (include\netanim.h). */
#include <math.h>
#include <string.h>
#include "netanim.h"
#include "geom.h"

void quatSlerp(const float *a, const float *b, float t, float *out);   /* 0x407aa0 (src\math\quat.c) */

/* @ 0x4ec400  item i (NULL outside 0 .. count - 1) */
unsigned char *netRingAt(NETRING *r, int i)
{
    if (i > -1 && i < r->count)
        return r->buf + r->itemSize * i;
    return NULL;
}

/* @ 0x4ec420  item i's data past the 5-byte header */
unsigned char *netRingData(NETRING *r, int i)
{
    if (i > -1 && i < r->count)
        return netRingAt(r, i) + 5;
    return NULL;
}

static float timeOf(NETRING *r, int i)
{
    float t;
    memcpy(&t, netRingAt(r, i), 4);
    return t;
}

/* @ 0x4ec450  where t lies between items i and i + 1, clamped to 0 .. 1 (1 when their times are the same; 0 for
 * an i without a successor) */
float netRingFrac(NETRING *r, int i, float t)
{
    double a, b, f;
    if (i < 0 || r->count - 2 < i)
        return 0.0f;
    a = timeOf(r, i);
    b = timeOf(r, i + 1);
    if (fabs(b - a) < 1e-06)
        return 1.0f;
    f = ((double)t - a) / (b - a);
    if (f < 0.0)
        return 0.0f;
    if (1.0 < f)
        return 1.0f;
    return (float)f;
}

/* @ 0x4ec4f0  a received item: an item with flag 1 empties the ring first; an item not newer than the newest is
 * dropped; with 50 the oldest goes (memmove) and the newest slot is overwritten; the ring's flags are the item's */
void netRingAdd(NETRING *r, const unsigned char *item)
{
    float t;
    memcpy(&t, item, 4);
    if (item[4] & 1)
        r->count = 0;
    if (0 < r->count && t <= timeOf(r, r->count - 1))
        return;
    if (0x31 < r->count) {
        memmove(r->buf, r->buf + r->itemSize, (size_t)(r->itemSize * 0x31));
        memcpy(netRingAt(r, r->count - 1), item, (size_t)r->itemSize);
        r->flags = item[4];
        return;
    }
    memcpy(r->buf + r->itemSize * r->count, item, (size_t)r->itemSize);
    r->count = r->count + 1;
    r->flags = item[4];
}

/* @ 0x4ec5b0  the play-out clock's step: the target is the item delayItems before the newest (its time +
 * delayTime); off by more than maxErr (0.5 when below 0) the clock waits (dt 0) when ahead, jumps when behind;
 * else it slews by at most 10 % of dt. *out gets the dt used. */
void netRingClock(NETRING *r, float dt, float *out, float maxErr)
{
    double err, a, d = dt, c;
    float target, tenth, sign;
    int i;
    if (out)
        *out = 0.0f;
    if (0 < r->count) {
        if (r->count - 1 < r->delayItems)
            i = 0;
        else
            i = r->count - r->delayItems - 1;
        target = r->delayTime + timeOf(r, i);
        err = (double)target - ((double)dt + r->clock);     /* (x87: not rounded) */
        if (maxErr < 0.0f)
            maxErr = 0.5f;
        if (!(fabs(err) <= maxErr)) {
            if (err < 0.0) {
                d = 0.0;
                goto done;
            }
            c = (double)target - dt;
            r->clock = (float)c;
            err = (double)target - (c + dt);
        }
        tenth = (float)((double)dt * 0.1f);
        sign = 1.0f;
        if (err < 0.0)
            sign = -1.0f;
        a = fabs(err);
        if (a < 0.0)
            d = 0.0f * sign + (double)dt;
        else {
            if (!(a <= tenth))
                a = tenth;
            d = a * sign + dt;
        }
    }
done:
    r->clock = (float)(d + r->clock);
    if (out)
        *out = (float)d;
}

/* @ 0x4ec710  the last item older than t (-1 none) */
int netRingFind(NETRING *r, float t)
{
    int i = r->count;
    do {
        i = i - 1;
        if (i < 0)
            return -1;
    } while (t <= timeOf(r, i));
    return i;
}

/* @ 0x4ec6d0  the item before the clock: 1 when it has a successor to interpolate to */
int netRingCurrent(NETRING *r, int *index)
{
    int i = netRingFind(r, r->clock);
    *index = i;
    if (i < 0 || r->count - 1 <= i)
        return 0;
    return 1;
}

/* @ 0x4ecb10  position 3 x 16 bits over [-200, 200], the orientation (0x40d770), the sequence (8 bits), its time
 * 8 bits over [0, 5] */
void netAnimCharPack(const float *in, unsigned char *out)
{
    unsigned short v;
    int k;
    for (k = 0; k < 3; k++) {
        v = (unsigned short)quantize(in[k], 16, -200.0f, 200.0f);
        memcpy(out + 2 * k, &v, 2);
    }
    packQuat(in + 3, (QUATPACK *)(out + 6));
    out[12] = (unsigned char)*(const int *)(in + 7);
    out[13] = (unsigned char)quantize(in[8], 8, 0.0f, 5.0f);
}

/* @ 0x4ec9b0 */
void netAnimCharUnpack(const unsigned char *in, float *out)
{
    unsigned short v;
    int k;
    *(int *)(out + 7) = (int)(unsigned)in[12];
    out[8] = (float)dequantize(in[13], 8, 0.0f, 5.0f);
    for (k = 0; k < 3; k++) {
        memcpy(&v, in + 2 * k, 2);
        out[k] = (float)dequantize(v, 16, -200.0f, 200.0f);
    }
    unpackQuat((const QUATPACK *)(in + 6), out + 3);
}

/* @ 0x4ec7d0  the state between items i (a) and i + 1 (b) at the ring's clock: b's when they are 1 or more apart,
 * else the position linear and the orientation slerped (0x407aa0); the sequence and its time are b's. 0: i has no
 * successor. (The original's first argument, the instance, is not read.) */
int netAnimCharInterp(NETRING *r, int i, const float *a, const float *b, float *out)
{
    double g, dx, dy, dz;           /* (x87: the differences and products not rounded) */
    float f;
    if (i < 0 || r->count - 2 < i)
        return 0;
    f = netRingFrac(r, i, r->clock);
    memcpy(out, a, 9 * sizeof(float));
    dx = (double)a[0] - b[0];
    dy = (double)a[1] - b[1];
    dz = (double)a[2] - b[2];
    if (!(dz * dz + dy * dy + dx * dx < 1.0)) {
        memcpy(out, b, 9 * sizeof(float));
    } else {
        g = 1.0 - (double)f;
        out[0] = (float)(g * a[0] + (double)f * b[0]);
        out[1] = (float)((double)f * b[1] + g * a[1]);
        out[2] = (float)((double)f * b[2] + g * a[2]);
        quatSlerp(a + 3, b + 3, f, out + 3);
    }
    memcpy(out + 7, b + 7, 2 * sizeof(float));     /* (integer moves: the sequence is an int) */
    return 1;
}

/* @ 0x4ed770  position 3 x 16 bits over [-200, 200], the orientation (0x40d770), the momenta as floats */
void netAnimStonePack(const float *in, unsigned char *out)
{
    unsigned short v;
    int k;
    for (k = 0; k < 3; k++) {
        v = (unsigned short)quantize(in[k], 16, -200.0f, 200.0f);
        memcpy(out + 2 * k, &v, 2);
    }
    packQuat(in + 3, (QUATPACK *)(out + 6));
    memcpy(out + 12, in + 7, 6 * sizeof(float));
}

/* @ 0x4ed5f0 */
void netAnimStoneUnpack(const unsigned char *in, float *out)
{
    unsigned short v;
    int k;
    for (k = 0; k < 3; k++) {
        memcpy(&v, in + 2 * k, 2);
        out[k] = (float)dequantize(v, 16, -200.0f, 200.0f);
    }
    unpackQuat((const QUATPACK *)(in + 6), out + 3);
    memcpy(out + 7, in + 12, 6 * sizeof(float));
}
