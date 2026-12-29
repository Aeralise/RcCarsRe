/* The cars of the network game (include\netcar.h). Read from the decompiles of 0x4f4b90, 0x4f4bd0, 0x4f4c80,
 * 0x4f3f50, 0x4f4170, 0x4f4060, 0x4f3fa0, 0x4f5700, 0x4f4630, 0x4f46f0, 0x4f5050, 0x4f5100, 0x4f5180, 0x4f4b20,
 * 0x4f4ad0, 0x4ea060, 0x4ea360, 0x4ea3d0, 0x4ea630 and '$CAR' 0x3ed / 0x3f1 / 0x3f2 / 0x3f9 (0x4fc4e0).
 *
 *  - The own car (car data + 0x50 == 0): its network clock (+ 0x7e4) runs with every frame; its state goes out
 *    (net id 0, 35 bytes, non-sequential, no loop-back, 1000 ms) at 4 / 6 / 10 / 15 / 25 Hz for bpsLevel 0 .. 4
 *    (0x572004), at once when the event byte changes at levels 2 .. 4 (0x4f4c80); the sample carries the racer's lap
 *    distance, state and lap (0x4ea3d0).
 *  - A remote car (+ 0x50 == 4, its player in the controller + 0x14c): its samples go into a ring ordered by their
 *    clocks (0x4f3ec0); every frame (instead of the physics' sub-steps, 0x4f7010) the play-out 0x4f4170 runs its
 *    clock towards the newest sample (less 0.075 s at bpsLevel 0), slewing by at most 10 % of dt while the error is
 *    within 1.5 / 1.0 / 0.5 s (bpsLevel 0 / 1 / 2+), else jumping (or waiting when ahead); between two samples it
 *    interpolates (0x4f48d0; a reset - faster than 20 m/s between them - takes the later one) and plays the
 *    sample's events (0x502b30); past the newest it extrapolates (0x4f4060: an Euler step of the position and the
 *    rotation with the body's velocities, 0x4f3fa0 / 0x4f5700) and blends the correction (+ 0x235c) out
 *    (0x4f4530, 0x4f4630 / 0x4f46f0). A car whose player left (+ 0x7f8, '$CAR' 0x3ed) stands. On the host each new
 *    sample sets that racer's lap distance / state / lap (0x4ea360).
 *  - Contacts: a local car's contact with a remote one sends the remote car's change of momentum to its owner
 *    (net id 1, 0x2c bytes {other class, other number, '$CAR', car number, -1.0, dP, dL}, 0x4f5180); the owner applies
 *    it to its own car (0x4f5050 -> 0x475840), each pair at most once in 0.2 s (0x4f5100's table).
 *  - The finish: the own car's best lap (racer + 0x2c) to everybody (net id 2, guaranteed, 0x4f4b20); a remote car
 *    takes it (0x4f4ad0 -> 0x4ea060).
 *  - The race table (0x4ea630): the host sends every racer's row through GSRV (RACE's object, 1 / 1 / 2 / 2 / 2 per
 *    second, 0x56c19c); a client takes the host's order, states, gaps (rebased on its own car) and times.
 * Interim: the sender's own contact table (car data + 0x3f3c, 0x4f5180's first test) is not rebuilt - the 0.2 s
 * pair filter of the receiving side is used for sending too; the NETCAR contact ages run with the own car's frame. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rbody.h"
#include "carphys.h"
#include "racelogic.h"
#include "players.h"
#include "geom.h"
#include "gmnet.h"
#include "racers.h"
#include "netcar.h"

void quatMul(const float *a, const float *b, float *out);      /* 0x4079f0 (src\math\quat.c) */
void quatScale(float *q, float s);                              /* 0x407990 */
float quatLength(const float *q);                               /* 0x407890 */

static const int s_rate[5] = {4, 6, 10, 15, 25};                /* 0x572004 */
static const int s_tableRate[5] = {1, 1, 2, 2, 2};              /* 0x56c19c */

int netRaceRateOf(int bps)
{
    return s_tableRate[bps >= 0 && bps < 5 ? bps : 4];
}

static int bpsLevel(void)
{
    int b = gmRaceNetGetBps();
    return b >= 0 && b < 5 ? b : 4;
}

void netCarReset(NETCAR *c)
{
    memset(c, 0, sizeof(*c));
}

void netCarClearFresh(NETCAR *c)
{
    c->fresh = 0;
}

/* @ 0x4f4c80  the rate: at levels 2 .. 4 a changed event byte sends at once; else one state every 1 / rate s */
static int sendNow(NETCAR *c, unsigned events, float dt)
{
    int bps = bpsLevel();
    if (c->lastEvents != (unsigned char)events && bps != 1 && bps != 0) {
        c->lastEvents = (unsigned char)events;
        c->sendTime = 0.0f;
        return 1;
    }
    c->lastEvents = (unsigned char)events;
    c->sendPeriod = s_rate[bps] ? (float)(1.0 / (double)(unsigned)s_rate[bps]) : 0.02f;
    c->sendTime = dt + c->sendTime;
    if (c->sendTime < c->sendPeriod)
        return 0;
    c->sendTime = c->sendTime - c->sendPeriod;
    return 1;
}

/* @ 0x4ea3d0  the racer's lap distance (16 bits over +-1000), state and lap into the sample */
static void raceIntoSample(const RACECAR *rc, NETSAMPLE *s)
{
    RACERREC *r = raceFindRacer(rc);
    if (!r)
        return;
    s->lapDist = (unsigned short)quantize(r->lapDist, 16, -1000.0f, 1000.0f);
    s->lapState = (unsigned char)((s->lapState & 0xc3) | (r->state & 3));
    s->lapState = (unsigned char)((r->lap & 0xf) << 2 | (s->lapState & 0xc3));
}

/* @ 0x4f4bd0 (from 0x4f4b90, the own car only) */
void netCarSend(NETCAR *c, const CARPHYS *p, const RACECAR *rc, unsigned events, float dt)
{
    NETSAMPLE s;
    unsigned char out[0x23];
    c->clock = dt + c->clock;
    if (!sendNow(c, events, dt))
        return;
    memset(&s, 0, sizeof(s));
    s.clock = c->clock;
    carPhysSaveState(p, s.state);
    s.events = (unsigned char)events;
    raceIntoSample(rc, &s);
    netCarPack(&s, out);
    if (netSessionGetActive())
        gmNetSend(NET_TO_ALL, 0, out, 0x23, NETSEND_NONSEQ | NETSEND_NOLOOPBACK, 1000);
}

/* @ 0x4f3f50 */
void netCarGot(NETCAR *c, const void *data, unsigned size)
{
    NETSAMPLE s;
    if (!data || size < 0x23)               /* (rebuild only) */
        return;
    c->fresh = 1;
    netCarUnpack((const unsigned char *)data, &s);
    netCarRingAdd(&c->nSamples, c->samples, &s);
}

/* @ 0x4f3fa0 + 0x4f5700 (0x4f56c0)  the state after dt: the position by the body's velocity, the rotation by
 * 0.5 (0, w) q, everything else kept (an Euler step) */
static void eulerStep(const CARPHYS *p, const float *st, float dt, float *out)
{
    float d[32], w[4], q[4];
    int k;
    memset(d, 0, sizeof(d));
    d[0] = p->rb.vel[0];
    d[1] = p->rb.vel[1];
    d[2] = p->rb.vel[2];
    w[0] = 0.0f;
    w[1] = p->rb.omega[0];
    w[2] = p->rb.omega[1];
    w[3] = p->rb.omega[2];
    quatMul(w, p->rb.quat, q);
    quatScale(q, 0.5f);
    d[3] = q[0], d[4] = q[1], d[5] = q[2], d[6] = q[3];
    for (k = 0; k < 32; k++)
        out[k] = dt * d[k] + st[k];
}

/* @ 0x4f4060  past the newest sample: the car goes on by its velocities; a car whose player left stands */
static void extrapolate(NETCAR *c, CARPHYS *p, float dt)
{
    float st[32], out[32];
    if (c->left) {
        memset(p->rb.P, 0, sizeof(p->rb.P));
        memset(p->rb.L, 0, sizeof(p->rb.L));
        memset(p->rb.vel, 0, sizeof(p->rb.vel));
        memset(p->rb.omega, 0, sizeof(p->rb.omega));
        return;
    }
    carPhysSaveState(p, st);
    eulerStep(p, st, dt, out);
    carPhysLoadState(p, out);
}

/* @ 0x4f4630 / 0x4f46f0  the correction taken off / put on the car's state (a rotation that got shorter than 0.01:
 * the identity, 0x408040 of the unit matrix) */
static void applyCorr(NETCAR *c, CARPHYS *p, float sign)
{
    float st[32];
    int k;
    carPhysSaveState(p, st);
    for (k = 0; k < 32; k++)
        st[k] = sign > 0.0f ? c->corr[k] + st[k] : st[k] - c->corr[k];
    if (quatLength(st + 3) < 0.01) {
        st[3] = 1.0f;
        st[4] = st[5] = st[6] = 0.0f;
    }
    carPhysLoadState(p, st);
}

/* @ 0x4ea360  the host: a remote racer's lap distance / state / lap from its sample */
static void raceFromSample(const RACECAR *rc, const NETSAMPLE *s)
{
    RACERREC *r;
    if (gsGetMode() != 7 || (r = raceFindRacer(rc)) == NULL)
        return;
    r->lapDist = (float)dequantize(s->lapDist, 16, -1000.0f, 1000.0f);
    r->state = s->lapState & 3;
    r->remote = 1;
    r->lap = (s->lapState & 0x3c) >> 2;
}

/* @ 0x4f4170 */
void netCarPlay(NETCAR *c, CARPHYS *p, RACECAR *rc, float dt, int *events)
{
    int i;
    *events = -1;
    if (c->nSamples > 0) {
        const NETSAMPLE *last = &c->samples[c->nSamples - 1];
        float target, err, lim, a;
        if (c->fresh)
            raceFromSample(rc, last);
        target = bpsLevel() == 0 ? last->clock - 0.075f : last->clock;
        err = target - (dt + c->clock);
        lim = bpsLevel() == 0 ? 1.5f : bpsLevel() == 1 ? 1.0f : 0.5f;
        a = fabsf(err);
        if (a <= lim) {
            float s = dt * 0.1f, sign = err < 0.0f ? -1.0f : 1.0f;
            if (0.0f <= a && a <= 0.1f)
                s = s * a * 10.0f;
            if (0.0f <= a) {
                if (a <= s)
                    s = a;
            } else
                s = 0.0f;
            dt = sign * s + dt;
        } else {
            if (err < 0.0f)
                return;
            c->clock = err + c->clock - 1e-06f;
        }
    }
    c->clock = dt + c->clock;
    i = netCarFind(c->nSamples, c->samples, c->clock);
    if (i >= 0) {
        if (i < c->nSamples - 1) {
            float st[32];
            int jumped = netCarInterp(c, i, c->clock, st);
            carPhysLoadState(p, st);
            *events = c->samples[i].events;             /* 0x502b30 */
            if (jumped == 0)
                netCarResync(c, i + 1);
            else
                memset(c->corr, 0, sizeof(c->corr));
            goto tail;
        }
        if (c->fresh) {
            float a[32], b[32];
            int k;
            extrapolate(c, p, dt);
            carPhysSaveState(p, a);
            carPhysLoadState(p, c->samples[i].state);
            extrapolate(c, p, c->clock - c->samples[i].clock);
            carPhysSaveState(p, b);
            for (k = 0; k < 32; k++)
                c->corr[k] = k < 7 ? a[k] - b[k] : 0.0f;
            goto tail;
        }
    }
    applyCorr(c, p, -1.0f);
    extrapolate(c, p, dt);
tail:
    netCarDecay(c, dt);
    applyCorr(c, p, 1.0f);
    c->nPlayed = 1;
    c->played[0].clock = c->clock;
    carPhysSaveState(p, c->played[0].state);
}

/* @ 0x4f5100  the pair's contact remembered (the slot of the same pair, or one older than 1 s, or a new one) */
static void contactRemember(NETCAR *c, int cls, int nmb)
{
    int i, n = c->nContacts;
    for (i = 0; i < n; i++)
        if ((c->contactWith[i][0] == cls && c->contactWith[i][1] == nmb) || 1.0f < c->contactAge[i])
            break;
    if (i == n) {
        if (n >= 10)
            return;
        c->nContacts = n + 1;
    }
    c->contactWith[i][0] = cls;
    c->contactWith[i][1] = nmb;
    c->contactAge[i] = 0.0f;
}

static int contactRecent(const NETCAR *c, int cls, int nmb)
{
    int i;
    for (i = 0; i < c->nContacts; i++)
        if (c->contactWith[i][0] == cls && c->contactWith[i][1] == nmb && c->contactAge[i] < 0.2f)
            return 1;
    return 0;
}

void netCarContactAge(NETCAR *c, float dt)
{
    int i;
    for (i = 0; i < c->nContacts; i++)
        c->contactAge[i] = dt + c->contactAge[i];
}

/* @ 0x4f5050  {other class, other number, '$CAR', our number, -1, dP, dL}: applied to the own body unless the pair
 * had one within 0.2 s */
void netCarContactIn(NETCAR *c, CARPHYS *own, int carNumber, const void *data, unsigned size)
{
    int v[4];
    float dP[3], dL[3];
    if (!data || size < 0x2c)
        return;
    memcpy(v, data, 16);
    if ((unsigned)v[2] != GMP_FOURCC('$', 'C', 'A', 'R') || v[3] != carNumber)
        return;
    if (contactRecent(c, v[0], v[1]))
        return;
    memcpy(dP, (const char *)data + 0x14, 12);
    memcpy(dL, (const char *)data + 0x20, 12);
    rbAddImpulse(&own->rb, dP, dL);                 /* 0x475840 */
    contactRemember(c, v[0], v[1]);
    logLevel(5, "NETCAR: contact from car %i taken: dP %.3f %.3f %.3f\n", v[1], dP[0], dP[1], dP[2]);
}

/* @ 0x4f5180  the remote car's change of momentum to its owner (to all, with loop-back, unreliable) */
void netCarContactOut(NETCAR *own, int fromNumber, int toNumber, const float *dP, const float *dL)
{
    unsigned char b[0x2c];
    int v[4];
    float m1 = -1.0f;
    if (own && contactRecent(own, GMP_FOURCC('$', 'C', 'A', 'R'), toNumber))
        return;
    v[0] = (int)GMP_FOURCC('$', 'C', 'A', 'R');
    v[1] = fromNumber;
    v[2] = (int)GMP_FOURCC('$', 'C', 'A', 'R');
    v[3] = toNumber;
    memcpy(b, v, 16);
    memcpy(b + 0x10, &m1, 4);
    memcpy(b + 0x14, dP, 12);
    memcpy(b + 0x20, dL, 12);
    gmNetSend0(NET_TO_ALL, 1, b, 0x2c, 0);
    if (own)
        contactRemember(own, GMP_FOURCC('$', 'C', 'A', 'R'), toNumber);
}

/* @ 0x4f5180 with no object (0x4f34e0, a walker's kick): {-1, -1, '$CAR', the car, -1, dP, dL}, no pair test */
void netCarKickOut(int toNumber, const float *dP, const float *dL)
{
    unsigned char b[0x2c];
    int v[4];
    float m1 = -1.0f;
    v[0] = -1;
    v[1] = -1;
    v[2] = (int)GMP_FOURCC('$', 'C', 'A', 'R');
    v[3] = toNumber;
    memcpy(b, v, 16);
    memcpy(b + 0x10, &m1, 4);
    memcpy(b + 0x14, dP, 12);
    memcpy(b + 0x20, dL, 12);
    gmNetSend0(NET_TO_ALL, 1, b, 0x2c, 0);
    logLevel(5, "NETCAR: a kick of the remote car %d to its owner: dP %.3f %.3f %.3f\n", toNumber, dP[0], dP[1], dP[2]);
}

/* @ 0x4f4b20  {our number, best lap} guaranteed, no loop-back */
void netCarFinish(int carNumber, const RACECAR *rc)
{
    float best = 0.0f;
    int v[2];
    int mode = gsGetMode();
    if (mode != 7 && mode != 8)
        return;
    raceGetRacer(rc, NULL, NULL, NULL, &best, NULL);
    v[0] = carNumber;
    memcpy(&v[1], &best, 4);
    gmNetSend0(NET_TO_ALL, 2, v, 8, NETSEND_GUARANTEED | NETSEND_NOLOOPBACK);
}

/* @ 0x4f4ad0 -> 0x4ea060 */
void netCarBestLap(const RACECAR *rc, int carNumber, int mode, const void *data, unsigned size)
{
    int v[2];
    RACERREC *r;
    if (!data || size < 8)
        return;
    memcpy(v, data, 8);
    if (v[0] != carNumber)
        return;
    if (mode != 4) {
        logLevel(5, "somebody wants to syncronize with %s\n", rc->name ? rc->name : "");
        return;
    }
    if ((r = raceFindRacer(rc)) == NULL) {
        logLevel(5, "can't syncronize time of best lap for %s\n", rc->name ? rc->name : "");
        return;
    }
    memcpy(&r->bestLap, &v[1], 4);
}

/* ---- the race table (0x4ea630) ---- */

static RACETAB s_tab;               /* 0x14b1018 */

/* RACE 0x25b (0x4ea340): the host's table as GSRV delivered it */
void netRaceTableGot(const GSRVPART *part)
{
    if (!part || !part->data)
        return;
    memset(&s_tab, 0, sizeof(s_tab));
    s_tab.size = part->len > (int)sizeof(s_tab.data) ? (int)sizeof(s_tab.data) : part->len;
    memcpy(s_tab.data, part->data, (size_t)s_tab.size);
}

static int carNumberOf(const RACECAR *c)
{
    return c && c->obj ? c->obj->nmb : -1;
}

/* the record as the original's 32-bit layout, which raceTabAdd (0x4ebde0) reads by offset: the state + 4, the average
 * speed + 0x10, the race time + 0x14, the gap + 0x1c. (2026-12-07, players: the network results' times 0:03 .. 0:06
 * and speeds 800 .. 980 km/h: in the x64 build the RACECAR pointer is 8 bytes, so the offsets read the high half of
 * the pointer as the state, the average speed as the race time, the lap distance as the speed and the lap time as
 * the gap) */
static const unsigned char *rec32(const RACERREC *r, unsigned char *out)
{
    memset(out, 0, 0x64);
    memcpy(out + 0x04, &r->state, 4);
    memcpy(out + 0x08, &r->lap, 4);
    memcpy(out + 0x0c, &r->lapDist, 4);
    memcpy(out + 0x10, &r->avgSpeed, 4);
    memcpy(out + 0x14, &r->raceTime, 4);
    memcpy(out + 0x18, &r->lapTime, 4);
    memcpy(out + 0x1c, &r->gap, 4);
    return out;
}

void netRaceTable(float raceTime)
{
    unsigned char packed[0x64];
    int mode = gsGetMode(), n = 0, i, k, cnt, finished = 0;
    RACERREC *rec = raceRecords(&n), copy[6];
    RACETABROW rows[6];
    const RACECAR *active = racersPlayerCar(0);
    unsigned def;
    if (mode == 7) {
        raceTabClear(&s_tab);
        for (i = 0; i < n; i++)
            if (rec[i].state == 2)
                finished = 1;
        for (i = 0; i < n; i++)
            raceTabAdd(&s_tab, rec32(&rec[i], packed), finished ? 2 : i == 0 ? 1 : 0, carNumberOf(rec[i].car));
        gsrvQueue(gmpFindAddress(GMP_FOURCC('R', 'A', 'C', 'E'), 0), s_tab.size, s_tab.data, 0);
        return;
    }
    if (mode != 8 || n <= 0 || n > 6)
        return;
    memcpy(copy, rec, (size_t)n * sizeof(RACERREC));
    memcpy(&def, &raceTime, 4);
    cnt = raceTabRead(&s_tab, rows, def);
    if (s_tab.size <= 0)
        return;
    if (cnt != n) {
        logLevel(5, "can't syncronyze race data: different number of racers (%i, %i)\n", n, cnt);
        return;
    }
    for (k = 0; k < cnt; k++) {
        RACECAR *car = NULL;
        for (i = 0; i < n; i++)
            if (carNumberOf(copy[i].car) == rows[k].car)
                car = copy[i].car;
        if (!car) {
            logLevel(5, "can't syncronyze race data: can't find car %i\n", rows[k].car);
            return;
        }
    }
    for (k = 0; k < cnt; k++) {
        memset(&rec[k], 0, sizeof(RACERREC));
        for (i = 0; i < n; i++)
            if (carNumberOf(copy[i].car) == rows[k].car) {
                rec[k] = copy[i];
                break;
            }
        if (!rec[k].car)
            continue;
        if (rec[k].car != active)
            rec[k].state = rows[k].state;
        rec[k].gap = rows[k].gap;
        memcpy(&rec[k].raceTime, &rows[k].timeA, 4);
        memcpy(&rec[k].avgSpeed, &rows[k].timeB, 4);
        rec[k].car->state = rec[k].state;
        rec[k].place = k;
        if (rec[k].state == 2)
            rec[k].finalPlace = k;
    }
    {
        RACERREC *me = raceFindRacer(active);
        if (me) {
            float g = me->gap;
            for (k = 0; k < cnt; k++)
                rec[k].gap = rec[k].gap - g;
        }
    }
    logLevel(6, "statistics is successfully syncronized\n");
}
