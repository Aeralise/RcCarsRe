/* The pure wire-format and play-out functions of the network game (include\netwire.h), read from the decompiles /
 * disassembly of 0x4926d0, 0x492750, 0x492780, 0x4927d0, 0x492a50 .. 0x492b40 (the message builder), 0x4f4d90,
 * 0x4f4ee0, 0x4f57a0 .. 0x4f58c0 (the state's accessors), 0x4f3ec0, 0x4f44e0, 0x4f48d0, 0x4f4a20, 0x4f47b0,
 * 0x4f4530, 0x49d8d0, 0x4ebdd0, 0x4ebde0, 0x4ebe90 and 0x40d190 .. 0x40d7b0 (the quantisers, src\math\geom.c).
 * Compared with the original by harness\nettest.c. Rebuild only: every length from the network is checked. */
#include <math.h>
#include <string.h>
#include "geom.h"
#include "follow.h"
#include "netwire.h"

/* @ 0x4926d0 (0x492b20 / 0x492a50 / 0x492a90)  [header: kind 0, one id byte (0x10)][net id][payload]; the size */
int netMsgBuild(unsigned char *out, int cap, unsigned char netId, const void *data, int size)
{
    if (!out || size < 0 || cap < 2 + (data ? size : 0))
        return 0;
    out[0] = 0x10;
    out[1] = netId;
    if (!data)
        return 2;
    if (size)
        memcpy(out + 2, data, (size_t)size);
    return 2 + size;
}

/* @ 0x492750  the header's kind (bits 0-1; 0 a table message, 1 a remote gmp call) */
int netMsgKind(const unsigned char *msg, int size)
{
    if (!msg || size == 0)
        return 0;
    return msg[0] & 3;
}

/* @ 0x492780  the net id of a kind-0 message */
unsigned netMsgId(const unsigned char *msg, int size)
{
    if (!msg || size == 0 || (msg[0] & 3) != 0 || size < 2)     /* (size < 2: rebuild only) */
        return 0;
    return msg[1];
}

/* @ 0x4927d0  the payload after the header and its id bytes; NULL when the id bytes reach one short of the end
 * (the original's test, so a 1-byte payload also reads as none) */
const unsigned char *netMsgPayload(const unsigned char *msg, int size, int *payload)
{
    int body, ids;
    if (!payload)
        return NULL;
    if (!msg || size == 0)
        return NULL;
    body = size - 1;
    ids = msg[0] >> 4;
    *payload = body - ids;
    if (ids > body) {                           /* (rebuild only) */
        *payload = 0;
        return NULL;
    }
    if (ids + 1 == body)
        return NULL;
    return msg + 1 + ids;
}

static void put16(unsigned char *p, int v)
{
    unsigned short s = (unsigned short)v;
    memcpy(p, &s, 2);
}

static unsigned get16(const unsigned char *p)
{
    unsigned short s;
    memcpy(&s, p, 2);
    return s;
}

/* @ 0x4f4d90  the car state into its 35 bytes: event byte, clock, position (3 x 16 bits over +-200), rotation
 * (0x40d770), linear / angular momentum (18-bit direction, 14-bit length over 0 .. 100), six wheels (8 bits over
 * 0 .. 0.3), steering (8 bits over +-50), lap distance, state / lap */
void netCarPack(const NETSAMPLE *in, unsigned char *out)
{
    QUATPACK q;
    int i, v;
    memcpy(out + 1, &in->clock, 4);
    out[0] = in->events;
    memcpy(out + 0x20, &in->lapDist, 2);
    out[0x22] = in->lapState;
    put16(out + 5, quantize(in->state[0], 16, -200.0f, 200.0f));
    put16(out + 7, quantize(in->state[1], 16, -200.0f, 200.0f));
    put16(out + 9, quantize(in->state[2], 16, -200.0f, 200.0f));
    packQuat(in->state + 3, &q);
    memcpy(out + 0xb, &q.xyz, 4);
    memcpy(out + 0xf, &q.w, 2);
    v = packVec(in->state + 7, 0x12, 0.0f, 100.0f);
    memcpy(out + 0x11, &v, 4);
    v = packVec(in->state + 10, 0x12, 0.0f, 100.0f);
    memcpy(out + 0x15, &v, 4);
    out[0x1f] = (unsigned char)quantize(in->state[25], 8, -50.0f, 50.0f);
    for (i = 0; i < 6; i++)
        out[0x19 + i] = (unsigned char)quantize(in->state[13 + i], 8, 0.0f, 0.3f);
}

/* @ 0x4f4ee0  the 35 bytes back (the floats not sent are 0) */
void netCarUnpack(const unsigned char *in, NETSAMPLE *out)
{
    QUATPACK q;
    int i, v;
    memcpy(&out->clock, in + 1, 4);
    out->events = in[0];
    memcpy(&out->lapDist, in + 0x20, 2);
    out->lapState = in[0x22];
    memset(out->state, 0, sizeof(out->state));
    out->state[0] = (float)dequantize((int)get16(in + 5), 16, -200.0f, 200.0f);
    out->state[1] = (float)dequantize((int)get16(in + 7), 16, -200.0f, 200.0f);
    out->state[2] = (float)dequantize((int)get16(in + 9), 16, -200.0f, 200.0f);
    memcpy(&q.xyz, in + 0xb, 4);
    memcpy(&q.w, in + 0xf, 2);
    unpackQuat(&q, out->state + 3);
    memcpy(&v, in + 0x11, 4);
    unpackVec(v, 0x12, 0.0f, 100.0f, out->state + 7);
    memcpy(&v, in + 0x15, 4);
    unpackVec(v, 0x12, 0.0f, 100.0f, out->state + 10);
    out->state[25] = (float)dequantize(in[0x1f], 8, -50.0f, 50.0f);
    for (i = 0; i < 6; i++)
        out->state[13 + i] = (float)dequantize(in[0x19 + i], 8, 0.0f, 0.3f);
}

/* @ 0x4f3ec0  a sample into the ring, if it is newer than the newest; a full ring (50) loses its oldest */
void netCarRingAdd(int *n, NETSAMPLE *ring, const NETSAMPLE *s)
{
    int k = *n;
    if (k >= 1 && !(ring[k - 1].clock < s->clock))
        return;
    if (k < 50) {
        ring[k] = *s;
        *n = k + 1;
        return;
    }
    memmove(ring, ring + 1, 0x1acc);
    ring[k - 1] = *s;
    *n = k;
}

/* @ 0x4f44e0  the newest sample older than t (0 when none is; -1 without samples) */
int netCarFind(int n, const NETSAMPLE *ring, float t)
{
    int i;
    if (n < 1)
        return -1;
    for (i = n - 1; i >= 0; i--)
        if (ring[i].clock < t)
            return i;
    return 0;
}

/* @ 0x4f4a20  1 when the car moved faster than 20 m/s x 1.01 between the two samples (a reset: no blending) */
int netCarJumped(const NETSAMPLE *a, const NETSAMPLE *b)
{
    float dt = b->clock - a->clock;
    double dx, dy, dz;
    if (!(1e-06f < dt))
        return 0;
    dx = ((double)b->state[0] - a->state[0]) / dt;
    dy = ((double)b->state[1] - a->state[1]) / dt;
    dz = ((double)b->state[2] - a->state[2]) / dt;
    return (double)20.0f * 20.0f * 1.01f < dz * dz + dy * dy + dx * dx;
}

/* @ 0x4f48d0  the state between samples i and i + 1 at t (linear in every float; the fraction kept in 0 .. 1);
 * after a jump the later sample itself, and 1 */
int netCarInterp(const NETCAR *c, int i, float t, float *out)
{
    const NETSAMPLE *a = &c->samples[i], *b = &c->samples[i + 1];
    float f = b->clock - a->clock;
    int k, j;
    if (1e-06f <= fabsf(f)) {
        f = (float)(((double)t - a->clock) / f);
        if (f < 0.0f)
            f = 0.0f;
        else if (!(f <= 1.0f))
            f = 1.0f;
    } else
        f = 1.0f;
    j = netCarJumped(a, b);
    if (j == 0) {
        for (k = 0; k < 32; k++) {
            float v0 = a->state[k], v1 = b->state[k], v = v0;
            if (0.0f <= f && (v = v1, f <= 1.0f))
                v = (float)(((double)v1 - v0) * f + v0);
            out[k] = v;
        }
        return 0;
    }
    memcpy(out, b->state, sizeof(b->state));
    return j;
}

/* @ 0x4f47b0  after a new sample k: the state played out at the time of the newest played sample against the
 * interpolation of the samples there; their difference in position and rotation is the correction (the played
 * record is then dropped - the original moves only (count - i - 1) bytes, which with its single record is none) */
void netCarResync(NETCAR *c, int k)
{
    float tmp[32], tc;
    int i, j, m, rest;
    if (c->nPlayed <= 0 || c->nSamples <= 1)
        return;
    i = netCarFind(c->nPlayed, c->played, c->samples[k].clock);
    if (i < 0)
        return;
    tc = c->played[i].clock;
    j = netCarFind(c->nSamples, c->samples, tc);
    if (j < 0 || j == c->nSamples - 1)
        return;
    netCarInterp(c, j, tc, tmp);
    for (m = 0; m < 32; m++)
        c->corr[m] = m < 7 ? c->played[i].state[m] - tmp[m] : 0.0f;
    rest = c->nPlayed - i - 1;
    if (rest > 0)
        memmove(&c->played[0], &c->played[i], (size_t)rest);
    c->nPlayed = rest;
}

/* @ 0x4f4530  the correction goes to 0: each float by twice its size a second (the position at least 0.1, the rest
 * at least 1); a position correction over 0.3 m is dropped at once */
void netCarDecay(NETCAR *c, float dt)
{
    double x = c->corr[0], y = c->corr[1], z = c->corr[2];
    int i, keep = z * z + y * y + x * x <= 0.09f;
    for (i = 0; i < 32; i++) {
        if (keep) {
            float r = fabsf(c->corr[i]);
            r = r + r;
            if (i < 3) {
                if (r < 0.1f)
                    r = 0.1f;
                else if (2e+06f < r)
                    r = 2e+06f;
            } else if (r < 1.0f)
                r = 1.0f;
            else if (2e+06f < r)
                r = 2e+06f;
            c->corr[i] = (float)moveTowards(c->corr[i], 0.0f, r, dt);
        } else
            c->corr[i] = 0.0f;
    }
}

/* modern (server features, not in the original): a vote passes with more than half of its eligible voters (a
 * votekick's target is not one), fails when half or more said no */
int netVoteResult(int eligible, int yes, int no)
{
    if (eligible <= 0)
        return -1;
    if (yes * 2 > eligible)
        return 1;
    if (no * 2 >= eligible)
        return -1;
    return 0;
}

/* @ 0x4ebdd0 */
void raceTabClear(RACETAB *t)
{
    t->count = 0;
    t->used = 0;
    t->size = 0;
}

/* @ 0x4ebde0  a racer's row: gap (16 bits over +-600, racer + 0x1c), a byte {car & 7, state (+ 4) << 3, kind << 5}
 * and for kind 2 (somebody finished) the two times (+ 0x14, + 0x10). The record is in the original's 32-bit layout
 * (the x64 build packs its RACERREC so first: netcar.c rec32). Bit 7 of the byte is an uninitialised stack
 * bit in the original; 0 here (no reader looks at it). */
void raceTabAdd(RACETAB *t, const void *racer, int kind, int carNumber)
{
    const unsigned char *r = (const unsigned char *)racer;
    unsigned char row[11];
    int n = 3, st;
    float gap;
    if (t->used + 11 > (int)sizeof(t->data))    /* (rebuild only) */
        return;
    memcpy(&st, r + 4, 4);
    memcpy(&gap, r + 0x1c, 4);
    row[2] = (unsigned char)((((kind & 3) << 2 | (st & 3)) << 3) | (carNumber & 7));
    put16(row, quantize(gap, 16, -600.0f, 600.0f));
    if (0 < kind && 1 < kind) {
        memcpy(row + 3, r + 0x14, 4);
        memcpy(row + 7, r + 0x10, 4);
        n = 11;
    }
    memcpy(t->data + t->used, row, (size_t)n);
    t->count++;
    t->used += n;
    t->size = t->used;
}

/* @ 0x4ebe90  the rows back; the count */
int raceTabRead(RACETAB *t, RACETABROW *rows, unsigned defTime)
{
    t->used = 0;
    t->count = 0;
    if (t->size <= 0)
        return 0;
    do {
        const unsigned char *p = t->data + t->used;
        int n = 3, kind;
        if (t->used + 3 > (int)sizeof(t->data) || t->count >= 6)    /* (rebuild only) */
            break;
        rows->car = p[2] & 7;
        rows->state = p[2] >> 3 & 3;
        kind = p[2] >> 5 & 3;
        rows->gap = (float)dequantize((int)get16(p), 16, -600.0f, 600.0f);
        rows->timeA = defTime;
        rows->timeB = 0;
        if (0 < kind && 1 < kind) {
            if (t->used + 11 > (int)sizeof(t->data))
                break;
            memcpy(&rows->timeA, p + 3, 4);
            memcpy(&rows->timeB, p + 7, 4);
            n = 11;
        }
        rows++;
        t->count++;
        t->used += n;
    } while (t->used < t->size);
    return t->count;
}
