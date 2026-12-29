/* The level objects' network component "netAnim" (RCCARS.exe 0x4a0b00 .. 0x4a0d20, the network part of the game's
 * post procedure 0x4a4680, 0x4ebf70 .. 0x4ec960, 0x4eca40), read from the decompiles:
 *  - which objects have it (0x4a0b00 / 0x4a0d20): People 'PEOP', Dog 'DOG$', Guard 'GUAM', Stone 'STON' and a
 *    road car 'RDCR' with a tower (its data + 0x334), in the network modes, when the class's rate for the
 *    session's bpsLevel is at least 1 (sends per second, bpsLevel 0 .. 4: PEOP 0x56b7c8 {-1, 4, 10, 10, 15}, STON
 *    0x56b7dc {-1, -1, 10, 15, 25}, DOG$ 0x56b7f0, GUAM 0x56b804, RDCR 0x56b818 {-1, 4, 10, 15, 25});
 *    0x4a0b90: a client's copy (mode 8), 0x4a0bc0: the host's object (mode 7);
 *  - the classes' settings (0x4a0c20): the characters (PEOP / DOG$ / GUAM) item 0x29 bytes, sent 0x13, the ring's
 *    clock 4 items behind the newest, pack 0x4eca40, unpack 0x4ec9b0, apply 0x4ec750, last 0x4ec960; RDCR 9 / 9,
 *    pack 0x517f30, no unpacker, apply 0x517f80, last 0x507450 (empty); STON 0x39 / 0x29, pack 0x4ed690, unpack
 *    0x4ed5f0, apply 0x4ecba0, last 0x4ecef0;
 *  - the component (0x4ec020 init, 0x4ec0d0 term, 0x4ec0b0 rate, 0x4ec100 the messages): at the object's 0x6d it
 *    is made and registered with GSRV at its rate (0x4a6240; host and clients register in the same order); every
 *    frame (msg 3, not while the game is idle) the host's object, unless its flag 1 ("off") was set in this frame
 *    and the last one, adds dt to its clock and to its contact ages (the header's timers: the stones' recent hits,
 *    0x4ed470), and queues {f32 clock, u8 flags} + the class's payload in the bundle (guaranteed with flag 1); a
 *    client (0x25b) unpacks a part into the ring (0x4ec4f0), and every frame - unless the newest part has flag 1 -
 *    steps the ring's clock (0x4ec5b0) and applies the item before it (with its successor: 0x95, else 0x96).
 * Rebuild only: the component is kept in this file's table by instance, not inside the class's data (People + 0x200,
 * Dog + 0x198, Guard + 0x14, RoadCar + 0x3c4, Stone + 0x298 in the original); a part shorter than the class's sent
 * size is dropped. Test aid RCCARSRE_NETOBJLOG=<seconds>: every netted level object's place on the race clock. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "r3dscene.h"
#include "rbody.h"
#include "netobj.h"
#include "gmnet.h"
#include "roadcar.h"
#include "stone.h"
#include "netsync.h"
#include "players.h"
#include "race.h"
#include "rc_base.h"
#include "d3d8emu.h"

void mtxGetPos(const float *m, float *out);                         /* 0x40cbb0 */
void mtxTranslate(float *m, float x, float y, float z, int mode);   /* 0x40c880 */
void quatNormalize(float *q);                                       /* 0x4078d0 */
void quatToMatrix(const float *q, float *m);                        /* 0x407d40 */
float raceClock(void);                                              /* 0x4a0e90 (racelogic.c) */

#define CLS_PEOP 0x50454f50u
#define CLS_DOG  0x444f4724u
#define CLS_GUAM 0x4755414du
#define CLS_RDCR 0x52444352u
#define CLS_STON 0x53544f4eu

typedef struct NETCOMPCFG {         /* 0x4a0c20: 9 dwords */
    int itemSize, rawSize, rate, delayItems;
    float delayTime;
    NETPACKFN pack;
    NETUNPACKFN unpack;
    NETAPPLYFN apply;
    NETNOITEMFN last;
} NETCOMPCFG;

typedef struct NETCOMP {            /* 0x4ec020: 0x97 dwords */
    int on;                         /* +0x00 */
    float time;                     /* +0x04 the header (0x4ebf70, 0x23 dwords): the object's clock */
    unsigned flags;                 /* +0x08 bit 0: off (the class sets it, the host sends it guaranteed) */
    unsigned lastFlags;             /* +0x0c */
    int rate;                       /* +0x10 sends per second */
    int nTimers;                    /* +0x14 the contact ages in use (STON 0x4ed470) */
    float timers[10];               /* +0x18 */
    int pairs[10][2];               /* +0x40 {class, number} of each */
    NETRING ring;                   /* +0x90 */
    NETPACKFN pack;                 /* +0x24c */
    NETUNPACKFN unpack;             /* +0x250 */
    NETAPPLYFN apply;               /* +0x254 */
    NETNOITEMFN last;               /* +0x258 */
    int modern;                     /* (modern) a Spider / Seagull: its parts go by netsync.c, not GSRV */
    float sendTimer;                /* (modern) since its last part */
} NETCOMP;

typedef struct NETOBJ {
    R3DINST *inst;
    NETCOMP c;
} NETOBJ;

#define NETOBJ_MAX 512
static NETOBJ *s_obj;
static int s_nObj;
static unsigned char s_send[0x100];     /* 0x14b13d4 */
static unsigned char s_item[0x100];     /* 0x14b12d4 */

static const int s_ratePeop[5] = {-1, 4, 10, 10, 15};   /* 0x56b7c8 */
static const int s_rateSton[5] = {-1, -1, 10, 15, 25};  /* 0x56b7dc */
static const int s_rateDog[5] = {-1, 4, 10, 15, 25};    /* 0x56b7f0 */
static const int s_rateGuam[5] = {-1, 4, 10, 15, 25};   /* 0x56b804 */
static const int s_rateRdcr[5] = {-1, 4, 10, 15, 25};   /* 0x56b818 */

static int netMode(void)
{
    int m = gsGetMode();
    return m == 7 || m == 8;
}

/* @ 0x4a0d20 */
int netObjRate(R3DINST *inst)
{
    int bps = gmRaceNetGetBps();
    if (bps < 0 || bps > 4)
        bps = 4;
    switch (inst->clsId) {
    case CLS_PEOP:
        return s_ratePeop[bps];
    case CLS_DOG:
        return s_rateDog[bps];
    case CLS_GUAM:
        return s_rateGuam[bps];
    case CLS_RDCR:
        return s_rateRdcr[bps];
    case CLS_STON:
        return s_rateSton[bps];
    case NS_CLS_SPDR:               /* modern (the added sync, src\modern\netsync.c): 10 a second, any bpsLevel */
    case NS_CLS_GULL:
        return netSyncOn() ? 10 : -1;
    }
    return -1;
}

/* @ 0x4a0b00  (the original returns the component's place in the class's data) */
int netObjHas(R3DINST *inst)
{
    if (!inst || !inst->data || !netMode())
        return 0;
    switch (inst->clsId) {
    case CLS_PEOP:
    case CLS_DOG:
    case CLS_GUAM:
    case CLS_STON:
    case NS_CLS_SPDR:               /* (modern: only in a session with the added sync, netObjRate) */
    case NS_CLS_GULL:
        break;
    case CLS_RDCR:
        if (!roadcarHasTower(inst))
            return 0;
        break;
    default:
        return 0;
    }
    return netObjRate(inst) >= 1;
}

int netObjRemote(R3DINST *inst)             /* @ 0x4a0b90 */
{
    return gsGetMode() == 8 && netObjHas(inst);
}

int netObjServer(R3DINST *inst)             /* @ 0x4a0bc0 */
{
    return gsGetMode() == 7 && netObjHas(inst);
}

int netObjNet(R3DINST *inst)                /* @ 0x4a0bf0 */
{
    return netObjServer(inst) || netObjRemote(inst);
}

static NETCOMP *comp(R3DINST *inst)
{
    int i;
    for (i = 0; i < s_nObj; i++)
        if (s_obj[i].inst == inst)
            return &s_obj[i].c;
    return NULL;
}

void netObjSetOff(R3DINST *inst, int off)
{
    NETCOMP *c = comp(inst);
    if (c)
        c->flags = (c->flags & ~1u) | (off ? 1u : 0u);  /* (the extra bits kept, netObjSetExtra) */
}

void netObjSetExtra(R3DINST *inst, int v)
{
    NETCOMP *c = comp(inst);
    if (c)
        c->flags = (c->flags & 1u) | ((unsigned)(v & 0x7f) << 1);
}

int netObjRemoteExtra(R3DINST *inst)
{
    NETCOMP *c = comp(inst);
    return c ? (int)((c->ring.flags >> 1) & 0x7f) : 0;
}

int netObjRemoteOff(R3DINST *inst)
{
    NETCOMP *c = comp(inst);
    return c ? (int)(c->ring.flags & 1) : 1;
}

NETRING *netObjRing(R3DINST *inst)
{
    NETCOMP *c = comp(inst);
    return c ? &c->ring : NULL;
}

/* rebuild only (modern GuardShotSync, src\game\burst.c): how far a client's copy plays behind the host's newest
 * part: the newest item's host time less the play-out clock, 0 .. 2 s (0: no ring, nothing yet) */
float netObjLag(R3DINST *inst)
{
    NETRING *r = netObjRing(inst);
    const unsigned char *it;
    float t, lag;
    if (!r || r->count < 1 || !(it = netRingAt(r, r->count - 1)))
        return 0.0f;
    memcpy(&t, it, 4);
    lag = t - r->clock;
    return lag < 0.0f ? 0.0f : lag > 2.0f ? 2.0f : lag;
}

/* @ 0x4ec0b0 */
void netObjSetRate(R3DINST *inst, int rate)
{
    NETCOMP *c = comp(inst);
    if (!c)
        return;
    c->rate = rate;
    gsrvSetRate(inst->addr, rate);
}

/* the header's recent hits (the stones: 0x4ed4e0 / 0x4ed3a0's test): the pair hit it within 0.2 s */
int netObjHitRecent(R3DINST *inst, unsigned cls, int nmb)
{
    NETCOMP *c = comp(inst);
    int i;
    for (i = 0; c && i < c->nTimers; i++)
        if ((unsigned)c->pairs[i][0] == cls && c->pairs[i][1] == nmb && c->timers[i] < 0.2f)
            return 1;
    return 0;
}

/* @ 0x4ed470  the pair remembered with age 0: in its old entry or in one older than 1 s, else in a new one (10) */
void netObjHitRemember(R3DINST *inst, unsigned cls, int nmb)
{
    NETCOMP *c = comp(inst);
    int i, n;
    if (!c)
        return;
    n = c->nTimers;
    for (i = 0; i < n; i++)
        if (((unsigned)c->pairs[i][0] == cls && c->pairs[i][1] == nmb) || 1.0f < c->timers[i])
            goto store;
    if (n >= 10)
        return;
    c->nTimers = n + 1;
    i = n;
store:
    c->pairs[i][0] = (int)cls;
    c->pairs[i][1] = nmb;
    c->timers[i] = 0.0f;
}

/* ---- the characters' callbacks ---- */

/* @ 0x4eca40  the instance's place, orientation (normalised) and sequence (the new one while a blend runs) */
int netAnimCharPackInst(R3DINST *inst, unsigned char *out, unsigned cap, unsigned *len)
{
    float s[9], m[16];
    if (cap < 0x24)
        return 0;
    *len = 0xe;
    memset(s, 0, sizeof(s));
    mtxGetPos(inst->matrix, s);                         /* 0x407eb0 */
    memcpy(m, inst->matrix, sizeof(m));
    mtxTranslate(m, 0.0f, 0.0f, 0.0f, MTX_SET);
    quatFromMatrix(m, s + 3);
    quatNormalize(s + 3);                               /* 0x4078d0 */
    if (!inst->blending) {
        *(int *)(s + 7) = inst->seqCur;
        s[8] = inst->seqTime;
    } else {
        *(int *)(s + 7) = inst->blendNewSeq;
        s[8] = inst->blendNewStart;
    }
    netAnimCharPack(s, out);
    return 1;
}

/* @ 0x4ec8e0  the state onto the instance: the matrix, a sequence change (0x44bdc0, blend -1), the sequence on by dt */
static void charSet(R3DINST *inst, const float *s, float dt)
{
    float m[16];
    quatToMatrix(s + 3, m);
    mtxTranslate(m, s[0], s[1], s[2], MTX_SET);
    instSetMatrix(inst, m, 0);
    if (*(const int *)(s + 7) != inst->seqCur)
        instBlendTo(inst, *(const int *)(s + 7), s[8], -1.0f);
    instAdvance(inst, dt, 0, NULL);
}

/* @ 0x4ec750 */
void netAnimCharApply(R3DINST *inst, NETRING *r, int i, float dt)
{
    float s[9], a[9], b[9];
    if (!(1e-06f <= dt) || i < 0 || r->count - 2 < i)
        return;
    memcpy(a, netRingAt(r, i) + 5, sizeof(a));
    memcpy(b, netRingAt(r, i + 1) + 5, sizeof(b));
    if (netAnimCharInterp(r, i, a, b, s))
        charSet(inst, s, dt);
}

/* @ 0x4ec960  the newest item as it is */
void netAnimCharLast(R3DINST *inst, NETRING *r, float dt)
{
    float s[9];
    if (!(1e-06f <= dt) || r->count < 1)
        return;
    memcpy(s, netRingAt(r, r->count - 1) + 5, sizeof(s));
    charSet(inst, s, dt);
}

static void charUnpack(const unsigned char *in, unsigned char *out)
{
    float s[9];
    netAnimCharUnpack(in, s);
    memcpy(out, s, sizeof(s));
}

static void noop(R3DINST *inst, NETRING *r, float dt)  /* 0x507450 */
{
    (void)inst, (void)r, (void)dt;
}

/* @ 0x4a0c20 */
static int config(R3DINST *inst, NETCOMPCFG *cfg)
{
    memset(cfg, 0, sizeof(*cfg));
    switch (inst->clsId) {
    case CLS_PEOP:
    case CLS_DOG:
    case CLS_GUAM:
    case NS_CLS_SPDR:
    case NS_CLS_GULL:
        cfg->unpack = charUnpack;
        cfg->pack = netAnimCharPackInst;
        cfg->apply = netAnimCharApply;
        cfg->last = netAnimCharLast;
        cfg->itemSize = 0x29;
        cfg->rawSize = 0x13;
        cfg->delayItems = 4;
        cfg->delayTime = 0.0f;
        break;
    case CLS_RDCR:
        cfg->pack = roadcarNetPack;
        cfg->unpack = NULL;
        cfg->apply = roadcarNetApply;
        cfg->last = noop;
        cfg->itemSize = 9;
        cfg->rawSize = 9;
        break;
    case CLS_STON:
        cfg->unpack = stoneNetUnpack;
        cfg->pack = stoneNetPack;
        cfg->apply = stoneNetApply;
        cfg->last = stoneNetLast;
        cfg->itemSize = 0x39;
        cfg->rawSize = 0x29;
        break;
    default:
        break;
    }
    cfg->rate = netObjRate(inst);
    return 1;
}

/* @ 0x4ec020 (with 0x4ebf70 the header, 0x4ec340 the ring) */
static int compInit(NETCOMP *c, const NETCOMPCFG *cfg)
{
    memset(c, 0, sizeof(*c));
    c->flags = 1;
    c->rate = -1;
    c->ring.flags = 1;
    c->ring.delayItems = cfg->delayItems >= 0 && cfg->delayItems <= 9 ? cfg->delayItems : 0;
    c->ring.delayTime = cfg->delayTime <= -1.0f || 1.0f <= cfg->delayTime ? 0.0f : cfg->delayTime;
    c->ring.itemSize = cfg->itemSize;
    c->ring.rawSize = cfg->rawSize;
    c->ring.buf = (unsigned char *)memCalloc(NETRING_ITEMS, (size_t)cfg->itemSize);
    if (!c->ring.buf)
        return 0;
    c->pack = cfg->pack;
    c->unpack = cfg->unpack;
    c->apply = cfg->apply;
    c->last = cfg->last;
    c->rate = cfg->rate;
    c->on = 1;
    return 1;
}

/* @ 0x4ec0d0 */
static void compTerm(NETCOMP *c)
{
    if (!c->on)
        return;
    memFree(c->ring.buf);           /* 0x4ec3d0 */
    c->ring.buf = NULL;
    c->ring.itemSize = 0;
    c->on = 0;
}

/* @ 0x4ebfb0  the header {clock, flags} and the class's payload; *len the bytes */
static int packPart(R3DINST *inst, NETCOMP *c, unsigned char *out, unsigned cap, unsigned *len)
{
    unsigned n = cap;
    int r = 1;
    if (cap < 5)
        return 0;
    memcpy(out, &c->time, 4);
    out[4] = (unsigned char)c->flags;
    *len = 5;
    if (c->pack) {
        r = c->pack(inst, out + 5, cap - 5, &n);
        *len += n;
    }
    return r;
}

/* @ 0x4ec100 */
static void compMsg(int msg, void *param, R3DINST *inst, NETCOMP *c)
{
    float dt = g_gmp.dt, used;
    unsigned len = 0;
    int i;
    if (!netObjNet(inst))
        return;
    switch (msg) {
    case GMP_INIT:
        if (!c->modern)
            gsrvRegister(inst->addr, c->rate);
        return;
    case GMP_TERM:
        compTerm(c);
        return;
    case GMP_TIMER:
        if (gmpIsGMPIdle())
            return;
        if (!netObjServer(inst)) {      /* a client: the ring played out */
            if (c->ring.flags & 1) {
                c->ring.active = 0;
                return;
            }
            netRingClock(&c->ring, dt, &used, -1.0f);
            if (netRingCurrent(&c->ring, &i))
                c->apply(inst, &c->ring, i, used);
            else
                c->last(inst, &c->ring, used);
            c->ring.active = 0;
            return;
        }
        if ((c->flags & 1) && (c->lastFlags & 1))
            return;
        for (i = 0; i < c->nTimers; i++)
            c->timers[i] = dt + c->timers[i];
        c->time = dt + c->time;         /* 0x4ebfa0 */
        packPart(inst, c, s_send, 0xff, &len);
        if (c->modern) {                /* (modern: by netsync.c, at the class's rate; its "off" guaranteed) */
            c->sendTimer += dt;
            if (c->flags & 1)
                netSyncEvent(inst->clsId, inst->nmb, s_send, (int)len);
            else if (c->rate < 1 || c->sendTimer >= 1.0f / (float)c->rate) {
                c->sendTimer = 0.0f;
                netSyncState(inst->clsId, inst->nmb, s_send, (int)len);
            }
        } else
            gsrvQueue(inst->addr, (int)len, s_send, (int)(c->flags & 1));
        c->lastFlags = c->flags;
        return;
    case 0x25b: {                       /* a client: a part of the host's bundle */
        const GSRVPART *p = (const GSRVPART *)param;
        if (!p || !p->data)
            return;
        if (c->unpack) {
            if (p->len < (unsigned)c->ring.rawSize)
                return;
            memcpy(s_item, p->data, 5);
            c->unpack((const unsigned char *)p->data + 5, s_item + 5);
        } else {
            if (p->len < (unsigned)c->ring.rawSize)
                return;
            memcpy(s_item, p->data, (size_t)c->ring.rawSize);
        }
        netRingAdd(&c->ring, s_item);
        c->ring.active = 1;
        return;
    }
    }
}

/* the network part of 0x4a4680 for a level object (an address with flag 8 in modes 7 / 8): at 0x6d the component is
 * made (0x4a0c20 / 0x4ec020), then every message goes to 0x4ec100 while it is on */
void netObjPost(int msg, void *param, R3DINST *inst)
{
    NETCOMP *c;
    if (!inst || !inst->addr || !(inst->addr->flags & 8) || !netMode() || !netObjHas(inst))
        return;
    c = comp(inst);
    if (msg == GMP_INIT) {
        NETCOMPCFG cfg;
        if (!c) {
            if (!s_obj && !(s_obj = (NETOBJ *)memCalloc(NETOBJ_MAX, sizeof(NETOBJ))))
                return;
            if (s_nObj >= NETOBJ_MAX)
                return;
            s_obj[s_nObj].inst = inst;
            c = &s_obj[s_nObj++].c;
        }
        config(inst, &cfg);
        if (!compInit(c, &cfg)) {
            logErr("netAnimInit() for instanse: %s (adrID=%d, adrNmb=%d) failed", inst->name, inst->clsId, inst->nmb);
            return;
        }
        c->modern = inst->clsId == NS_CLS_SPDR || inst->clsId == NS_CLS_GULL;
        logLevel(5, "Instanse: %s (ID=%d, Nmb=%d) has built in net animation system\n", inst->name, inst->clsId,
                 inst->nmb);
    }
    if (!c || !c->on)
        return;
    compMsg(msg, param, inst, c);
    if (msg == GMP_TERM) {              /* (rebuild only: the table's entry goes) */
        int k = (int)(((NETOBJ *)((char *)c - offsetof(NETOBJ, c))) - s_obj);
        s_obj[k] = s_obj[--s_nObj];
        if (!s_nObj) {
            memFree(s_obj);
            s_obj = NULL;
        }
    }
}

/* rebuild only, a test aid (default off): RCCARSRE_NETOBJLOG=<seconds> - every <seconds> of the race clock (the host's,
 * a client's network clock) the place of every People / Dog / Guard / RoadCar / Stone / Crab instance, for comparing
 * the host's and a client's logs */
void netObjFrameLog(void)
{
    static int inited;
    static float every, next;
    R3DINST *i;
    float t;
    if (!inited) {
        const char *e = getenv("RCCARSRE_NETOBJLOG");
        inited = 1;
        every = e ? (float)atof(e) : 0.0f;
    }
    if (!(every > 0.0f) || !g_scene || !netMode() || !gmRaceScreen())
        return;
    t = raceClock();
    if (t < next - every * 2.0f)        /* a new race */
        next = 0.0f;
    if (t < next)
        return;
    next = (float)(floor(t / every) + 1.0) * every;
    {   /* RCCARSRE_NETOBJSHOT=<folder>: the frame of each logged moment as t_<race clock>.bmp */
        const char *dir = getenv("RCCARSRE_NETOBJSHOT");
        if (dir && *dir) {
            char path[MAX_PATH];
            _snprintf(path, sizeof(path), "%s\\t_%05.1f.bmp", dir, (double)(next - every));
            path[sizeof(path) - 1] = 0;
            d8DumpNextFrame(path);
        }
    }
    for (i = g_scene->list; i; i = i->older) {
        float p[3];
        unsigned c = i->clsId;
        if (c != CLS_PEOP && c != CLS_DOG && c != CLS_GUAM && c != CLS_RDCR && c != CLS_STON &&
            c != NS_CLS_SPDR && c != NS_CLS_GULL &&
            c != 0x43524142u /* CRAB */)
            continue;
        mtxGetPos(i->matrix, p);
        {
            NETCOMP *nc = comp(i);
            int off = nc && (gsGetMode() == 7 ? (nc->flags & 1) : (nc->ring.flags & 1));
            logMsg("NETOBJLOG %.1f %c%c%c%c %d %s %.3f %.3f %.3f%s%s", (double)(next - every), (char)(c >> 24),
                   (char)(c >> 16), (char)(c >> 8), (char)c, i->nmb, i->name, p[0], p[1], p[2],
                   c == CLS_RDCR ? roadcarNetLogState(i) : "", off ? " off" : "");
        }
    }
}
