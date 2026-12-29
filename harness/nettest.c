/* The network game's pure functions against the original (src\net\netwire.c, src\net\nettlv.c):
 *  - 0x4926d0 the GM_NET message (its global builder buffer), 0x492750 / 0x492780 / 0x4927d0 its parse;
 *  - 0x4f4d90 / 0x4f4ee0 the 35-byte car state (random states, every byte and float compared);
 *  - 0x4f3ec0 the sample ring, 0x4f44e0 the search, 0x4f4a20 the jump test, 0x4f48d0 the interpolation,
 *    0x4f47b0 the resync, 0x4f4530 the correction's decay (stand-in NETCAR blocks, the whole block compared);
 *  - 0x4ebde0 / 0x4ebe90 the race table (bit 7 of the row byte is an uninitialised stack bit in the original:
 *    masked);
 *  - 0x49a400 / 0x49a490 / 0x49a3a0 / 0x49a370 the TLV containers (the header's ptr field masked: the original's
 *    is a pointer, the rebuild's 0).
 * The original's log 0x401270 (0x4f4a20 logs a reset) is redirected to a stub while the tests run. */
#include <windows.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "peload.h"
#include "net.h"
#include "netwire.h"
#include "netanim.h"

typedef char netring_layout_check[sizeof(NETRING) == 0x1bc && offsetof(NETRING, corr) == 0x24 ? 1 : -1];

typedef unsigned char *(__cdecl *fn_build)(unsigned char, const void *, int, int *);
typedef unsigned (__cdecl *fn_kind)(const void *, int);
typedef const unsigned char *(__cdecl *fn_payload)(const void *, int, int *);
typedef void (__cdecl *fn_pack)(const void *, void *);
typedef void (__cdecl *fn_ring)(int *, void *, const void *);
typedef int (__cdecl *fn_find)(int, const void *, float);
typedef int (__cdecl *fn_jump)(const void *, const void *);
typedef int (__cdecl *fn_interp)(const void *, int, float, float *);
typedef void (__cdecl *fn_resync)(void *, int);
typedef void (__cdecl *fn_decay)(void *, float);
typedef void (__cdecl *fn_tabclr)(void *);
typedef void (__cdecl *fn_tabadd)(void *, const void *, int, int);
typedef int (__cdecl *fn_tabread)(void *, void *, unsigned);
typedef int (__cdecl *fn_tlvadd)(void *, unsigned, const void *, unsigned);
typedef int (__cdecl *fn_tlvget)(void *, unsigned, void *, unsigned, unsigned *);
typedef void *(__cdecl *fn_tlvfind)(void *, unsigned, unsigned *);
typedef void *(__cdecl *fn_tlvattach)(void *, int);
typedef void (__cdecl *fn_rbuf)(NETRING *, const void *);
typedef void (__cdecl *fn_rclk)(NETRING *, float, float *, float);
typedef int (__cdecl *fn_rfind)(NETRING *, float);
typedef float (__cdecl *fn_rfrac)(NETRING *, int, float);
typedef void (__cdecl *fn_ppack)(const void *, void *);
typedef int (__cdecl *fn_pinterp)(void *, NETRING *, int, const float *, const float *, float *);

static unsigned s_seed = 41057;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return s_seed >> 8;
}
static float rndf(float lo, float hi)
{
    return lo + (hi - lo) * (float)(rnd() & 0xffff) / 65535.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  %s\n", name, calls, calls - bad, bad, bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
}

static void __cdecl logStub(int level, const char *fmt, ...)
{
    (void)level, (void)fmt;
}

static void jmpTo(void *at, void *to, unsigned char *saved)
{
    DWORD old;
    unsigned char code[5];
    int rel = (int)((unsigned char *)to - ((unsigned char *)at + 5));
    code[0] = 0xe9;
    memcpy(code + 1, &rel, 4);
    VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(saved, at, 5);
    memcpy(at, code, 5);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
}

static void restore(void *at, const unsigned char *saved)
{
    DWORD old;
    VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, saved, 5);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
}

static void randSample(NETSAMPLE *s, float clock)
{
    int k;
    float q[4], n;
    memset(s, 0, sizeof(*s));
    s->events = (unsigned char)rnd();
    for (k = 0; k < 32; k++)
        s->state[k] = rndf(-60.0f, 60.0f);
    for (k = 0; k < 3; k++)
        s->state[k] = rnd() % 16 == 0 ? rndf(-300.0f, 300.0f) : rndf(-199.0f, 199.0f);
    for (k = 0; k < 4; k++)
        q[k] = rndf(-1.0f, 1.0f);
    n = (float)sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
    for (k = 0; k < 4; k++)
        s->state[3 + k] = rnd() % 8 == 0 ? q[k] : q[k] / (n > 1e-3f ? n : 1.0f);
    for (k = 0; k < 6; k++)
        s->state[13 + k] = rndf(-0.05f, 0.35f);
    s->state[25] = rndf(-60.0f, 60.0f);
    s->lapDist = (unsigned short)rnd();
    s->lapState = (unsigned char)rnd();
    s->clock = clock;
}

static void randRing(NETCAR *c, int n)
{
    int i;
    float t = rndf(0.0f, 100.0f);
    memset(c, 0, sizeof(*c));
    c->nSamples = n;
    for (i = 0; i < n; i++) {
        t += rnd() % 10 == 0 ? 0.0f : rndf(0.0f, 0.2f);
        randSample(&c->samples[i], t);
        if (i && rnd() % 6 == 0)            /* a slow car: no reset between the two */
            memcpy(c->samples[i].state, c->samples[i - 1].state, 12);
    }
    c->nPlayed = (int)(rnd() % 3);
    for (i = 0; i < c->nPlayed; i++)
        randSample(&c->played[i], rndf(c->samples[0].clock - 1.0f, t + 1.0f));
    for (i = 0; i < 32; i++)
        c->corr[i] = rnd() % 3 == 0 ? rndf(-0.4f, 0.4f) : rndf(-3.0f, 3.0f);
    if (rnd() % 3 == 0)
        c->corr[0] = c->corr[1] = c->corr[2] = rndf(-0.1f, 0.1f);
}

int test_net(int iters)
{
    static NETCAR c1, c2;
    long cM = 0, bM = 0, cS = 0, bS = 0, cR = 0, bR = 0, cI = 0, bI = 0, cD = 0, bD = 0, cT = 0, bT = 0, cL = 0, bL = 0;
    int i, k, fails = 0;
    unsigned char saved[5];
    jmpTo((void *)0x401270, (void *)logStub, saved);
    for (i = 0; i < iters; i++) {
        /* the GM_NET message */
        {
            unsigned char data[0x40], mine[0x50];
            int size = (int)(rnd() % 0x40), n1 = 0, n2, p1 = -7, p2 = -7;
            unsigned char id = (unsigned char)(rnd() % 0x13);
            const unsigned char *o, *a, *b;
            const void *src;
            for (k = 0; k < size; k++)
                data[k] = (unsigned char)rnd();
            src = rnd() % 8 ? (const void *)data : NULL;
            o = ORIG_FN(fn_build, 0x4926d0)(id, src, size, &n1);
            n2 = netMsgBuild(mine, sizeof(mine), id, src, size);
            cM++;
            if (!o || n1 != n2 || memcmp(o, mine, (size_t)n1))
                bM++;
            k = (int)(rnd() % (n2 + 1));
            if (rnd() % 4 == 0)
                mine[0] = (unsigned char)rnd();
            cM++;
            a = ORIG_FN(fn_payload, 0x4927d0)(mine, k, &p1);
            b = netMsgPayload(mine, k, &p2);
            if (k > 0 && ((mine[0] >> 4) <= k - 1)) {   /* (0x492750 / 0x492780: their callers take the low byte) */
                unsigned k1 = ORIG_FN(fn_kind, 0x492750)(mine, k) & 0xff, k2 = (unsigned)netMsgKind(mine, k);
                unsigned i1 = k >= 2 ? ORIG_FN(fn_kind, 0x492780)(mine, k) & 0xff : 0, i2 = k >= 2 ? netMsgId(mine, k) : 0;
                if (a != b || (a && p1 != p2) || k1 != k2 || i1 != i2) {
                    if (bM < 4)
                        printf("  net message: size %i hdr %02x: payload %p/%p %i/%i kind %u/%u id %u/%u\n", k,
                               mine[0], (void *)a, (void *)b, p1, p2, k1, k2, i1, i2);
                    bM++;
                }
            }
        }
        /* the car state */
        {
            NETSAMPLE s, u1, u2;
            unsigned char o1[0x23], o2[0x23];
            randSample(&s, rndf(-10.0f, 1000.0f));
            memset(o1, 0xcd, sizeof(o1));
            memset(o2, 0xcd, sizeof(o2));
            ORIG_FN(fn_pack, 0x4f4d90)(&s, o1);
            netCarPack(&s, o2);
            cS++;
            if (memcmp(o1, o2, sizeof(o1)))
                bS++;
            memset(&u1, 0xcd, sizeof(u1));
            memset(&u2, 0xcd, sizeof(u2));
            ORIG_FN(fn_pack, 0x4f4ee0)(o1, &u1);
            netCarUnpack(o1, &u2);
            u1.pad01[0] = u1.pad01[1] = u1.pad01[2] = u1.pad87 = 0;
            u2.pad01[0] = u2.pad01[1] = u2.pad01[2] = u2.pad87 = 0;
            cS++;
            if (memcmp(&u1, &u2, sizeof(u1)))
                bS++;
        }
        /* the ring, the search, the jump test */
        {
            NETSAMPLE s;
            int n1, n2, j;
            randRing(&c1, (int)(rnd() % 51));
            c2 = c1;
            randSample(&s, rnd() % 3 ? rndf(0.0f, 120.0f) : c1.nSamples ? c1.samples[c1.nSamples - 1].clock : 0.0f);
            n1 = c1.nSamples, n2 = c2.nSamples;
            ORIG_FN(fn_ring, 0x4f3ec0)(&n1, c1.samples, &s);
            netCarRingAdd(&n2, c2.samples, &s);
            cR++;
            if (n1 != n2 || memcmp(c1.samples, c2.samples, sizeof(c1.samples)))
                bR++;
            c1.nSamples = n1, c2.nSamples = n2;
            for (j = 0; j < 4; j++) {
                float t = rndf(-5.0f, 130.0f);
                if (j == 0 && n1)
                    t = c1.samples[rnd() % (unsigned)n1].clock;
                cR++;
                if (ORIG_FN(fn_find, 0x4f44e0)(n1, c1.samples, t) != netCarFind(n2, c2.samples, t))
                    bR++;
            }
            if (n1 > 1) {
                j = (int)(rnd() % (unsigned)(n1 - 1));
                cR++;
                if (ORIG_FN(fn_jump, 0x4f4a20)(&c1.samples[j], &c1.samples[j + 1]) !=
                    netCarJumped(&c2.samples[j], &c2.samples[j + 1]))
                    bR++;
            }
        }
        /* the interpolation and the resync */
        {
            randRing(&c1, (int)(rnd() % 49) + 2);
            c2 = c1;
            {
                float o1[32], o2[32], t;
                int j = (int)(rnd() % (unsigned)(c1.nSamples - 1)), r1, r2;
                t = rndf(c1.samples[j].clock - 0.1f, c1.samples[j + 1].clock + 0.1f);
                memset(o1, 0, sizeof(o1));
                memset(o2, 0, sizeof(o2));
                r1 = ORIG_FN(fn_interp, 0x4f48d0)(&c1, j, t, o1);
                r2 = netCarInterp(&c2, j, t, o2);
                cI++;
                if (r1 != r2 || memcmp(o1, o2, sizeof(o1)))
                    bI++;
                j = (int)(rnd() % (unsigned)c1.nSamples);
                ORIG_FN(fn_resync, 0x4f47b0)(&c1, j);
                netCarResync(&c2, j);
                cI++;
                if (memcmp(&c1, &c2, sizeof(c1)))
                    bI++;
            }
        }
        /* the decay */
        {
            float dt = rnd() % 5 == 0 ? rndf(0.0f, 2.0f) : rndf(0.0f, 0.05f);
            randRing(&c1, 0);
            c2 = c1;
            ORIG_FN(fn_decay, 0x4f4530)(&c1, dt);
            netCarDecay(&c2, dt);
            cD++;
            if (memcmp(c1.corr, c2.corr, sizeof(c1.corr)))
                bD++;
        }
        /* the race table */
        {
            RACETAB t1, t2;
            RACETABROW r1[6], r2[6];
            unsigned char rec[6][100];
            int n = (int)(rnd() % 7), j, a, b;
            unsigned def = rnd() << 8 ^ rnd();
            memset(&t1, 0, sizeof(t1));
            memset(&t2, 0, sizeof(t2));
            ORIG_FN(fn_tabclr, 0x4ebdd0)(&t1);
            raceTabClear(&t2);
            for (j = 0; j < n; j++) {
                int kind = (int)(rnd() % 4), car = (int)(rnd() % 12);
                float gap = rnd() % 8 == 0 ? rndf(-900.0f, 900.0f) : rndf(-600.0f, 600.0f);
                for (k = 0; k < 100; k++)
                    rec[j][k] = (unsigned char)rnd();
                memcpy(rec[j] + 0x1c, &gap, 4);
                ORIG_FN(fn_tabadd, 0x4ebde0)(&t1, rec[j], kind, car);
                raceTabAdd(&t2, rec[j], kind, car);
            }
            {
                int at = 0;
                while (at < t1.used && at < t2.used) {
                    int kind = t1.data[at + 2] >> 5 & 3;
                    t1.data[at + 2] &= 0x7f;
                    t2.data[at + 2] &= 0x7f;
                    at += kind > 1 ? 11 : 3;
                }
            }
            cT++;
            if (t1.count != t2.count || t1.used != t2.used || t1.size != t2.size || memcmp(t1.data, t2.data, (size_t)t1.used))
                bT++;
            memset(r1, 0, sizeof(r1));
            memset(r2, 0, sizeof(r2));
            a = ORIG_FN(fn_tabread, 0x4ebe90)(&t1, r1, def);
            b = raceTabRead(&t2, r2, def);
            cT++;
            if (a != b || memcmp(r1, r2, sizeof(r1)) || t1.count != t2.count || t1.used != t2.used)
                bT++;
        }
        /* the TLV containers */
        {
            unsigned char b1[0x120], b2[0x120], out1[0x40], out2[0x40];
            NETTLV *t1 = (NETTLV *)b1, *t2;
            unsigned tags[6], len, g1 = 0, g2 = 0, l1 = 0, l2 = 0;
            int j, ok = 1;
            memset(b1, 0, sizeof(b1));
            t1->cap = sizeof(b1) - 12;
            t1->ptr = (unsigned)(uintptr_t)(b1 + 12);
            t2 = netTlvCreate(sizeof(b2));
            for (j = 0; j < 6; j++)
                tags[j] = rnd() % 3 ? 0x41414141u + (unsigned)j : rnd();
            for (j = 0; j < 10; j++) {
                unsigned char d[0x40];
                unsigned tag = tags[rnd() % 6];
                len = rnd() % 5 ? 4 : rnd() % 0x30;
                for (k = 0; k < (int)len; k++)
                    d[k] = (unsigned char)rnd();
                if (ORIG_FN(fn_tlvadd, 0x49a400)(t1, tag, d, len) != netTlvAdd(t2, tag, d, len))
                    ok = 0;
            }
            memcpy(b2, t2, sizeof(b2));
            ((NETTLV *)b2)->ptr = t1->ptr;
            if (memcmp(b1, b2, 12 + t1->used))
                ok = 0;
            for (j = 0; j < 6; j++) {
                const void *f1, *f2;
                memset(out1, 0, sizeof(out1));
                memset(out2, 0, sizeof(out2));
                if (ORIG_FN(fn_tlvget, 0x49a490)(t1, tags[j], out1, sizeof(out1), &g1) !=
                    netTlvGet(t2, tags[j], out2, sizeof(out2), &g2) || g1 != g2 || memcmp(out1, out2, sizeof(out1)))
                    ok = 0;
                f1 = ORIG_FN(fn_tlvfind, 0x49a3a0)(t1, tags[j], &l1);
                f2 = netTlvFind(t2, tags[j], &l2);
                if ((f1 ? (const unsigned char *)f1 - b1 : -1) != (f2 ? (const unsigned char *)f2 - (unsigned char *)t2 : -1) ||
                    l1 != l2)
                    ok = 0;
            }
            {   /* a received copy attached */
                int size = (int)(12 + t1->used + (rnd() % 4 == 0 ? 1 : 0));
                memcpy(b2, b1, sizeof(b2));
                if ((ORIG_FN(fn_tlvattach, 0x49a370)(b1, size) != NULL) != (netTlvAttach(b2, size) != NULL))
                    ok = 0;
                ((NETTLV *)b2)->ptr = ((NETTLV *)b1)->ptr;
                if (memcmp(b1, b2, 12))
                    ok = 0;
            }
            netTlvFree(t2);
            cL++;
            if (!ok)
                bL++;
        }
    }
    {   /* the network objects' component (netanim.c): the ring, its clock, the characters' and the stones' payloads */
        static NETRING r1, r2;
        static unsigned char b1[NETRING_ITEMS * 0x39], b2[NETRING_ITEMS * 0x39];
        long cA = 0, bA = 0, cC = 0, bC = 0, cP = 0, bP = 0, cK = 0, bK = 0;
        for (i = 0; i < iters; i++) {
            int n = (int)(rnd() % 51), j, size = rnd() % 2 ? 0x29 : 0x39;
            float t = rndf(0.0f, 50.0f);
            memset(&r1, 0, sizeof(r1));
            r1.itemSize = size;
            r1.rawSize = size == 0x29 ? 0x13 : 0x29;
            r1.delayItems = (int)(rnd() % 10);
            r1.delayTime = rnd() % 3 ? 0.0f : rndf(-0.9f, 0.9f);
            r1.clock = rndf(-1.0f, 60.0f);
            r1.count = n;
            for (j = 0; j < n * size; j++)
                b1[j] = (unsigned char)rnd();
            for (j = 0; j < n; j++) {           /* the items' times rising */
                t += rnd() % 10 == 0 ? 0.0f : rndf(0.0f, 0.3f);
                memcpy(b1 + j * size, &t, 4);
            }
            memcpy(b2, b1, sizeof(b1));
            r2 = r1;
            r1.buf = b1, r2.buf = b2;
            {   /* 0x4ec4f0 the append */
                unsigned char item[0x40];
                float ti = rnd() % 4 ? t + rndf(-0.2f, 0.5f) : rndf(0.0f, 60.0f);
                for (j = 0; j < size; j++)
                    item[j] = (unsigned char)rnd();
                memcpy(item, &ti, 4);
                ORIG_FN(fn_rbuf, 0x4ec4f0)(&r1, item);
                netRingAdd(&r2, item);
                cA++;
                if (r1.count != r2.count || r1.flags != r2.flags || memcmp(b1, b2, (size_t)(r1.count * size)))
                    bA++;
            }
            {   /* 0x4ec5b0 the clock, 0x4ec710 the search, 0x4ec450 the fraction */
                float dt = rnd() % 5 ? rndf(0.0f, 0.05f) : rndf(0.0f, 2.0f), o1 = -7.0f, o2 = -7.0f;
                float maxErr = rnd() % 2 ? -1.0f : rndf(0.0f, 3.0f), tq = rndf(-1.0f, 70.0f);
                int k1, k2;
                ORIG_FN(fn_rclk, 0x4ec5b0)(&r1, dt, &o1, maxErr);
                netRingClock(&r2, dt, &o2, maxErr);
                cC++;
                if (memcmp(&r1.clock, &r2.clock, 4) || memcmp(&o1, &o2, 4))
                    bC++;
                k1 = ORIG_FN(fn_rfind, 0x4ec710)(&r1, tq);
                k2 = netRingFind(&r2, tq);
                cC++;
                if (k1 != k2)
                    bC++;
                if (r1.count > 0) {
                    float f1, f2;
                    j = (int)(rnd() % (unsigned)(r1.count + 1)) - 1;
                    f1 = ORIG_FN(fn_rfrac, 0x4ec450)(&r1, j, tq);
                    f2 = netRingFrac(&r2, j, tq);
                    cC++;
                    if (memcmp(&f1, &f2, 4))
                        bC++;
                }
            }
            {   /* 0x4ecb10 / 0x4ec9b0 the characters' payload, 0x4ed770 / 0x4ed5f0 the stones' */
                float s[13], u1[13], u2[13], q[4], l;
                unsigned char p1[0x24], p2[0x24];
                for (j = 0; j < 13; j++)
                    s[j] = rndf(-60.0f, 60.0f);
                for (j = 0; j < 3; j++)
                    s[j] = rnd() % 16 == 0 ? rndf(-300.0f, 300.0f) : rndf(-199.0f, 199.0f);
                for (j = 0; j < 4; j++)
                    q[j] = rndf(-1.0f, 1.0f);
                l = (float)sqrt(q[0] * q[0] + q[1] * q[1] + q[2] * q[2] + q[3] * q[3]);
                for (j = 0; j < 4; j++)
                    s[3 + j] = q[j] / (l > 1e-3f ? l : 1.0f);
                *(int *)(s + 7) = (int)(rnd() % 300);
                s[8] = rndf(-0.5f, 5.5f);
                memset(p1, 0xcd, sizeof(p1));
                memset(p2, 0xcd, sizeof(p2));
                ORIG_FN(fn_ppack, 0x4ecb10)(s, p1);
                netAnimCharPack(s, p2);
                cP++;
                if (memcmp(p1, p2, 14))
                    bP++;
                memset(u1, 0, sizeof(u1));
                memset(u2, 0, sizeof(u2));
                ORIG_FN(fn_ppack, 0x4ec9b0)(p1, u1);
                netAnimCharUnpack(p1, u2);
                cP++;
                if (memcmp(u1, u2, 9 * 4))
                    bP++;
                for (j = 7; j < 13; j++)
                    s[j] = rndf(-500.0f, 500.0f);
                memset(p1, 0xcd, sizeof(p1));
                memset(p2, 0xcd, sizeof(p2));
                ORIG_FN(fn_ppack, 0x4ed770)(s, p1);
                netAnimStonePack(s, p2);
                cP++;
                if (memcmp(p1, p2, 0x24))
                    bP++;
                ORIG_FN(fn_ppack, 0x4ed5f0)(p1, u1);
                netAnimStoneUnpack(p1, u2);
                cP++;
                if (memcmp(u1, u2, 13 * 4))
                    bP++;
            }
            if (size == 0x29 && r2.count > 1) {     /* 0x4ec7d0 the characters' interpolation */
                float a[9], b[9], o1[9], o2[9];
                int k1, k2;
                j = (int)(rnd() % (unsigned)(r2.count - 1));
                memcpy(a, netRingAt(&r2, j) + 5, sizeof(a));
                memcpy(b, netRingAt(&r2, j + 1) + 5, sizeof(b));
                for (k = 0; k < 9; k++) {
                    if (k == 7)
                        continue;
                    a[k] = rndf(-1.0f, 1.0f) + (k < 3 ? 10.0f : 0.0f);
                    b[k] = rnd() % 4 ? a[k] + rndf(-0.4f, 0.4f) : rndf(-1.0f, 1.0f);
                }
                memset(o1, 0, sizeof(o1));
                memset(o2, 0, sizeof(o2));
                k1 = ORIG_FN(fn_pinterp, 0x4ec7d0)(NULL, &r1, j, a, b, o1);
                k2 = netAnimCharInterp(&r2, j, a, b, o2);
                cK++;
                if (k1 != k2 || memcmp(o1, o2, sizeof(o1)))
                    bK++;
            }
        }
        fails += line("netanim ring add", cA, bA);
        fails += line("netanim ring clock", cC, bC);
        fails += line("netanim payloads", cP, bP);
        fails += line("netanim interpolation", cK, bK);
    }
    {   /* modern (server features, no original to compare with): the vote's majority over the eligible voters */
        static const int cases[][4] = {{3, 2, 0, 1}, {3, 1, 0, 0}, {3, 1, 2, -1}, {4, 2, 0, 0}, {4, 3, 0, 1}, {4, 1, 2, -1},
                                       {5, 3, 1, 1}, {2, 2, 0, 1}, {0, 0, 0, -1}, {5, 2, 2, 0}};
        int k, bad = 0;
        for (k = 0; k < (int)(sizeof(cases) / sizeof(cases[0])); k++)
            if (netVoteResult(cases[k][0], cases[k][1], cases[k][2]) != cases[k][3])
                bad++;
        fails += line("net vote rule", k, bad);
    }
    restore((void *)0x401270, saved);
    fails += line("net message", cM, bM);
    fails += line("net car state", cS, bS);
    fails += line("net sample ring", cR, bR);
    fails += line("net interpolation", cI, bI);
    fails += line("net correction", cD, bD);
    fails += line("net race table", cT, bT);
    fails += line("net TLV", cL, bL);
    return fails;
}
