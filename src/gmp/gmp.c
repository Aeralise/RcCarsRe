/* gmp: the engine's message system (0x43e2c0 - 0x4412e0), see gmp.h.
 * Behaviour follows the original exactly, including its quirks:
 * - the timer count is trimmed by looking at the entry one past the end (0x440040, 0x440140, 0x440270), so
 *   after a timer fires or is killed the highest live timer can drop out of the scanned range until a new
 *   timer raises the count again;
 * - a timer re-armed from its own handler is wiped when the handler returns;
 * - timers need a message queue (gmpSetTimer tests the queue size);
 * - GMP_SET_FOCUS gets the old owner's number in GMPFOCUS.id and an uninitialised GMPFOCUS.nmb (0 here).
 * Deviations, only where the original would crash: freed timers keep their copy buffer (the original clears the
 * pointer, so a later timer with copied data would write through NULL), and gmpGroupSetFocus does not touch a
 * focus that a handler cleared. The scripting registry of the GMP_* constants (0x43e040 - 0x43e240) belongs to
 * tio and is not here yet. Float steps match the x87 code at 53-bit precision. */
#include <stdlib.h>
#include <string.h>
#include "gmp.h"
#include "mem.h"

#ifdef _M_IX86      /* the original 32-bit layouts */
typedef char gmpaddr_size_check[sizeof(GMPADDR) == 0x40 ? 1 : -1];
typedef char gmpgroup_size_check[sizeof(GMPGROUP) == 0x34 ? 1 : -1];
typedef char gmpclass_size_check[sizeof(GMPCLASS) == 0x2c ? 1 : -1];
typedef char gmpmsg_size_check[sizeof(GMPMSG) == 0x2c ? 1 : -1];
#endif
typedef char gmpanim_size_check[sizeof(GMPANIM) == 0x70 ? 1 : -1];

#define ST_INIT 1u          /* initialised */
#define ST_DIRTY 2u         /* the sorted list is stale */
#define ST_NOPOST 4u        /* the running handler disabled the post procedure */
#define TIMER_ALWAYS 0x10000000u

GMPSTATE g_gmp;

void gmpResetState(void)
{
    memset(&g_gmp, 0, sizeof(g_gmp));
}

static int isAddr(const void *p)
{
    return p && *(const unsigned *)p == GMP_MAGIC;
}

/* @ 0x440960  call a handler (proc NULL: the address's own) with the profile and post procedures around it */
static int gmpCall(unsigned id, GMPADDR *addr, GMPPROC proc, int msg, void *param, GMPADDR *from)
{
    unsigned saved = 0;
    void *user = NULL;
    int r;
    if (g_gmp.profile)
        g_gmp.profile(msg, from, param, NULL, addr, id, 0);
    if (g_gmp.postProc) {
        saved = g_gmp.state & ST_NOPOST;
        g_gmp.state &= ~ST_NOPOST;
    }
    if (!proc)
        proc = addr->proc;
    if (addr)
        user = addr->user;
    r = proc(msg, from, param, user, addr);
    if (g_gmp.postProc) {
        if (!(g_gmp.state & ST_NOPOST))
            r = g_gmp.postProc(msg, from, param, user, addr, id, r);
        if (saved)
            g_gmp.state |= ST_NOPOST;
        else
            g_gmp.state &= ~ST_NOPOST;
    }
    if (g_gmp.profile)
        g_gmp.profile(msg, from, param, user, addr, id | 0x80000000u, r);
    return r;
}

static void reportError(int code, GMPADDR *from, void *param, unsigned id, int nmb, int msg, GMPADDR *infoAddr,
                        GMPADDR *addr)
{
    GMPERRINFO info;
    info.id = id;
    info.nmb = nmb;
    info.msg = msg;
    info.addr = infoAddr;
    g_gmp.errProc(code, from, param, &info, addr);
}

/* @ 0x43e970  gmpFindAddress that reports a missing address */
static GMPADDR *findAddressErr(unsigned id, int nmb, int code, int msg, void *param, GMPADDR *from)
{
    GMPADDR *a = gmpFindAddress(id, nmb);
    if (g_gmp.state & ST_INIT) {
        if (a)
            return a;
        if (g_gmp.errProc)
            reportError(code, from, param, id, nmb, msg, NULL, NULL);
    }
    return NULL;
}

/* @ 0x43e9f0  is addr a live slot pointer (magic and slot number match its place) */
static int checkAddress(GMPADDR *addr, int code, int msg, void *param, GMPADDR *from)
{
    if (!(g_gmp.state & ST_INIT))
        return 0;
    if (!addr) {
        if (g_gmp.errProc)
            reportError(code, from, param, 0, 0, msg, NULL, NULL);
        return 0;
    }
    if (addr->magic == GMP_MAGIC && (ptrdiff_t)addr->index == addr - g_gmp.slots)
        return 1;
    if (g_gmp.errProc)
        reportError(GMPE_BAD_ADDRESS, from, param, 0, 0, msg, addr, NULL);
    return 0;
}

/* ---- addresses ---- */

/* @ 0x43e2c0 */
GMPADDR *gmpCreateAddress(unsigned id, int nmb, unsigned flags, GMPPROC proc, void *user, int prio)
{
    if (!(g_gmp.state & ST_INIT))
        return NULL;
    return gmpCreateAddressParam(id, nmb, flags, proc, user, NULL, prio);
}

/* @ 0x43e300  proc NULL: the class procedure; prio -1: the class priority; nmb -1: gmpGetFreeNmb */
GMPADDR *gmpCreateAddressParam(unsigned id, int nmb, unsigned flags, GMPPROC proc, void *user,
                               void *createParam, int prio)
{
    GMPCLASS *cls = NULL;
    GMPADDR *a = NULL;
    int i, hi;
    if (!(g_gmp.state & ST_INIT) || id == 0)
        return NULL;
    if (!proc || prio == -1)
        cls = gmpFindClassID(id);
    if (!proc) {
        if (!cls)
            return NULL;
        proc = cls->proc;
    }
    if (prio == -1)
        prio = cls ? cls->prio : 0;
    if (nmb == -1)
        nmb = gmpGetFreeNmb(id);
    if (gmpFindAddress(id, nmb))
        return NULL;
    for (i = g_gmp.freeHint; i < g_gmp.cap; i++)
        if (g_gmp.slots[i].id == 0) {
            a = &g_gmp.slots[i];
            break;
        }
    if (!a) {
        for (i = 0;; i++) {
            if (i >= g_gmp.freeHint)
                return NULL;
            if (g_gmp.slots[i].id == 0)
                break;
        }
        a = &g_gmp.slots[i];
    }
    a->user = user;
    a->flags = flags;
    a->prio = prio;
    a->cls = cls;
    a->id = id;
    a->nmb = nmb;
    a->proc = proc;
    a->anim = 0;
    memset(a->rect, 0, sizeof(a->rect));
    a->color = 0;
    a->group = NULL;
    if (!gmpCall(id, a, proc, GMP_CREATE, createParam, NULL)) {
        a->id = 0;
        return NULL;
    }
    g_gmp.state |= ST_DIRTY;
    g_gmp.count++;
    hi = a->index + 1;
    if (g_gmp.hi < hi)
        g_gmp.hi = hi;
    if (g_gmp.freeHint < g_gmp.cap)
        g_gmp.freeHint++;
    return a;
}

/* @ 0x43e4c0 */
void gmpDestroyAddress(unsigned id, int nmb)
{
    GMPADDR *a = findAddressErr(id, nmb, GMPE_NOT_FOUND, 0, NULL, NULL);
    if (a)
        gmpDestroyAddressPtr(a);
}

static void postPurge(GMPADDR *addr);
static void timerPurge(GMPADDR *addr);

/* @ 0x43e4f0 */
int gmpDestroyAddressPtr(GMPADDR *addr)
{
    GMPGROUP *g;
    int i;
    if (!checkAddress(addr, GMPE_NOT_FOUND, 0, NULL, NULL))
        return 0;
    for (i = 0; i < 16; i++)
        if (g_gmp.focus[i] == addr)
            gmpSetFocus(NULL, i, NULL);
    g = addr->group;
    if (g) {
        int n = g->count;
        for (i = 0; i < n; i++)
            if (g->items[i] == addr) {
                if (i < n - 1)
                    memmove(&g->items[i], &g->items[i + 1], (size_t)(n - i - 1) * sizeof(g->items[0]));
                addr->group->count--;
                break;
            }
        if (addr->group->focus == addr)
            addr->group->focus = NULL;
    }
    postPurge(addr);
    timerPurge(addr);
    gmpCall(addr->id, addr, addr->proc, GMP_DESTROY, NULL, NULL);
    addr->id = 0;
    g_gmp.state |= ST_DIRTY;
    g_gmp.count--;
    for (i = 0; i < g_gmp.cap; i++)
        if (g_gmp.sorted[i] == addr) {
            g_gmp.sorted[i] = NULL;
            break;
        }
    while (g_gmp.hi > 0 && g_gmp.slots[g_gmp.hi - 1].id == 0)
        g_gmp.hi--;
    if (addr->index < g_gmp.freeHint)
        g_gmp.freeHint = addr->index;
    return 1;
}

/* @ 0x43e650  lowest number below the slot count not used by an address with this id (the slot count if all are) */
int gmpGetFreeNmb(unsigned id)
{
    int i, n;
    if (!id || !(g_gmp.state & ST_INIT))
        return 0;
    n = g_gmp.cap;
    memset(g_gmp.nmbUsed, 0, (size_t)(n / 8 + 1));
    for (i = 0; i < n; i++) {
        GMPADDR *a = &g_gmp.slots[i];
        if (a->id == id && (unsigned)a->nmb < (unsigned)n)
            g_gmp.nmbUsed[(unsigned)a->nmb >> 3] |= (unsigned char)(1u << (a->nmb & 7));
    }
    for (i = 0; i < n; i++)
        if (!(g_gmp.nmbUsed[i / 8] & (1u << (i % 8))))
            break;
    return i;
}

/* @ 0x43e730  with a one-entry cache */
GMPADDR *gmpFindAddress(unsigned id, int nmb)
{
    GMPADDR *c = g_gmp.cacheAddr;
    int i;
    if (g_gmp.cacheId == id && g_gmp.cacheNmb == nmb && c && c->id == id && c->nmb == nmb)
        return c;
    for (i = 0; i < g_gmp.hi; i++) {
        GMPADDR *a = &g_gmp.slots[i];
        if (a->id == id && a->nmb == nmb) {
            g_gmp.cacheId = id;
            g_gmp.cacheNmb = nmb;
            g_gmp.cacheAddr = a;
            return a;
        }
    }
    return NULL;
}

/* @ 0x43e7b0  next live address after addr (from the first with NULL) */
GMPADDR *gmpGetNextAddress(GMPADDR *addr, unsigned *id, int *nmb)
{
    int i;
    for (i = addr ? addr->index + 1 : 0; i < g_gmp.hi; i++) {
        GMPADDR *a = &g_gmp.slots[i];
        if (a->id) {
            if (id)
                *id = a->id;
            if (nmb)
                *nmb = a->nmb;
            return a;
        }
    }
    return NULL;
}

/* @ 0x43e810 */
int gmpSetUserData(GMPADDR *addr, void *user)
{
    if (!addr)
        return 0;
    if (!gmpCall(addr->id, addr, addr->proc, GMP_SET_USERDATA, user, NULL))
        return 0;
    addr->user = user;
    return 1;
}

/* @ 0x43e850  give focus slot 0..15 to addr (NULL clears it); the new owner may refuse */
int gmpSetFocus(GMPADDR *addr, int slot, void *param)
{
    GMPADDR *old;
    GMPFOCUS f;
    if (slot < 0 || slot >= 16)
        return 0;
    old = g_gmp.focus[slot];
    if (addr) {
        f.slot = slot;
        f.id = old ? (unsigned)old->nmb : 0;    /* sic: the original stores id, then nmb over it */
        f.nmb = 0;                              /* uninitialised in the original */
        f.param = param;
        if (!checkAddress(addr, GMPE_FOCUS, 0, &f, NULL))
            return 0;
        if (!gmpCall(addr->id, addr, addr->proc, GMP_SET_FOCUS, &f, NULL))
            return 0;
    }
    g_gmp.focus[slot] = addr;
    if (old) {
        f.slot = slot;
        f.id = addr ? addr->id : 0;
        f.nmb = addr ? addr->nmb : 0;
        f.param = param;
        gmpCall(old->id, old, old->proc, GMP_KILL_FOCUS, &f, NULL);
    }
    return 1;
}

/* @ 0x43e950 */
GMPADDR *gmpGetFocus(int slot)
{
    if (slot >= 0 && slot < 16)
        return g_gmp.focus[slot];
    return NULL;
}

/* @ 0x43eac0 */
int gmpShowAddress(GMPADDR *addr, int show)
{
    unsigned f;
    if (!addr)
        return 0;
    f = addr->flags;
    if (!show) {
        if (!(f & GMPA_VISIBLE))
            return 1;
        f &= ~GMPA_VISIBLE;
    } else {
        if (f & GMPA_VISIBLE)
            return 1;
        f |= GMPA_VISIBLE;
    }
    addr->flags = f;
    gmpCall(addr->id, addr, addr->proc, GMP_SHOW, &show, NULL);
    return 1;
}

/* @ 0x43eb10  the handler sees the new rectangle before it is stored */
int gmpSetRect(GMPADDR *addr, const float *rect)
{
    if (!addr || !rect)
        return 0;
    gmpCall(addr->id, addr, addr->proc, GMP_SET_RECT, (void *)rect, NULL);
    addr->rect[0] = rect[0];
    addr->rect[1] = rect[1];
    addr->rect[2] = rect[2];
    addr->rect[3] = rect[3];
    return 1;
}

/* @ 0x43eb60 */
int gmpGetRect(GMPADDR *addr, float *rect)
{
    if (!addr || !rect)
        return 0;
    rect[0] = addr->rect[0];
    rect[1] = addr->rect[1];
    rect[2] = addr->rect[2];
    rect[3] = addr->rect[3];
    return 1;
}

/* @ 0x43eba0  the handler may change the colour before it is stored */
int gmpSetColor(GMPADDR *addr, unsigned color)
{
    if (!addr)
        return 0;
    gmpCall(addr->id, addr, addr->proc, GMP_SET_COLOR, &color, NULL);
    addr->color = color;
    return 1;
}

/* @ 0x43ebe0 */
unsigned gmpGetColor(GMPADDR *addr)
{
    return addr ? addr->color : 0;
}

/* @ 0x43ebf0 */
int gmpStopRectAnim(GMPADDR *addr)
{
    if (!addr)
        return 0;
    addr->anim &= ~4u;
    return 1;
}

/* @ 0x43eef0  one colour byte: step it by dt (step != 0), store the colour, send the end message when done */
static void animChannel(GMPADDR *addr, GMPANIM *an, int c, int step)
{
    int done = 0;
    unsigned char v;
    if (!an->always && gmpIsGMPIdle())
        return;
    if (step)
        an->chan[c].time = (float)((double)g_gmp.dt + an->chan[c].time);
    if (!(an->chan[c].time > an->chan[c].length)) {     /* x87: not greater, NaN included */
        int span = (int)an->chan[c].to - (int)an->chan[c].from;
        double x = (double)span * an->chan[c].time / an->chan[c].length;
        v = (unsigned char)((unsigned char)(__int64)x + an->chan[c].from);
    } else {
        if (an->chan[c].endMsg)
            done = 1;
        v = an->chan[c].to;
        addr->anim &= ~(8u << c);
    }
    gmpSetColor(addr, (addr->color & ~(0xffu << (c * 8))) | ((unsigned)v << (c * 8)));
    if (done)
        gmpCall(addr->id, addr, NULL, an->chan[c].endMsg, NULL, NULL);
}

/* @ 0x43ec10  animate colour byte chan (0 B, 1 G, 2 R, 3 A) from -> to over length seconds; endMsg when done */
int gmpAnimColor(GMPADDR *addr, int chan, int from, int to, float length, int endMsg, int always)
{
    GMPANIM *an;
    int c;
    if (!addr || chan < 0 || chan > 3)
        return 0;
    an = &g_gmp.anims[addr->index];
    memset(&an->chan[chan], 0, sizeof(an->chan[chan]));
    addr->anim |= 8u << chan;
    an->chan[chan].from = (unsigned char)from;
    an->chan[chan].to = (unsigned char)to;
    an->chan[chan].length = length;
    an->chan[chan].time = 0.0f;
    an->chan[chan].endMsg = endMsg;
    an->always = always;
    for (c = 0; c < 4; c++)
        if (addr->anim & (8u << c))
            animChannel(addr, an, c, 0);
    return 1;
}

/* @ 0x43ed30 */
int gmpStopColorAnim(GMPADDR *addr)
{
    if (!addr)
        return 0;
    addr->anim &= 0xffffff87u;
    return 1;
}

/* @ 0x43ed90  per frame */
static void animStep(GMPADDR *addr)
{
    GMPANIM *an;
    int c;
    if (!(addr->anim & 0x7c))
        return;
    an = &g_gmp.anims[addr->index];
    if ((addr->anim & 4) && (an->always || !gmpIsGMPIdle())) {
        double t = (double)g_gmp.dt + an->time;
        an->time = (float)t;
        if (!(t > an->length)) {
            float r[4];
            r[0] = (float)((double)an->from[0] + ((double)an->to[0] - an->from[0]) * (t / an->length));
            for (c = 1; c < 4; c++)
                r[c] = (float)((double)an->from[c] + ((double)an->to[c] - an->from[c]) * ((double)an->time / an->length));
            gmpSetRect(addr, r);
        } else {
            gmpStopRectAnim(addr);
            gmpSetRect(addr, an->to);
            if (an->endMsg)
                gmpCall(addr->id, addr, NULL, an->endMsg, NULL, NULL);
        }
    }
    for (c = 0; c < 4; c++)
        if (addr->anim & (8u << c))
            animChannel(addr, an, c, 1);
}

/* @ 0x43f530 */
GMPGROUP *gmpGetGroup(GMPADDR *addr)
{
    if (isAddr(addr))
        return addr->group;
    return NULL;
}

/* @ 0x43f550  visible, and so is its group's address */
int gmpIsVisible(GMPADDR *addr)
{
    GMPADDR *ga;
    if (!isAddr(addr) || !(addr->flags & GMPA_VISIBLE))
        return 0;
    if (!addr->group)
        return 1;
    ga = addr->group->addr;
    return !ga || (ga->magic == GMP_MAGIC && (ga->flags & GMPA_VISIBLE));
}

/* ---- messages ---- */

/* @ 0x440420 */
int gmpSendMsg(GMPADDR *addr, int msg, void *param, GMPADDR *from)
{
    if (!addr) {
        if (g_gmp.errProc)
            reportError(GMPE_NO_TARGET, from, param, 0, 0, msg, NULL, NULL);
        return 0;
    }
    if (addr->magic == GMP_MAGIC)
        return gmpCall(addr->id, addr, addr->proc, msg, param, from);
    if (g_gmp.errProc)
        reportError(GMPE_BAD_ADDRESS, from, param, 0, 0, msg, NULL, addr);
    return 0;
}

/* @ 0x440390 */
int gmpSendMsgId(unsigned id, int nmb, int msg, void *param, GMPADDR *from)
{
    GMPADDR *a = gmpFindAddress(id, nmb);
    if (a)
        return gmpSendMsg(a, msg, param, from);
    if (g_gmp.errProc)
        reportError(GMPE_NO_TARGET, from, param, id, nmb, msg, NULL, NULL);
    return 0;
}

/* @ 0x440a50  one receiver of a broadcast: a class (cls) or an address */
static int bcastOne(unsigned filter, GMPCLASS *cls, GMPADDR *addr, int msg, void *param, unsigned flags,
                    GMPADDR *from, int *result, unsigned *failId, int *failNmb)
{
    unsigned id;
    GMPPROC proc;
    if (!cls) {
        if (!addr)
            return 1;
        id = addr->id;
        proc = addr->proc;
        if (!id || (filter && id != filter))
            return 1;
        if ((flags & GMPB_NOT_SENDER) && addr == from)
            return 1;
        if ((flags & GMPB_FLAGGED) && !(addr->flags & GMPA_CLASS_TICK))
            return 1;
        if ((flags & GMPB_VISIBLE) && !(addr->flags & GMPA_VISIBLE))
            return 1;
    } else {
        proc = cls->proc;
        id = cls->id;
    }
    if (!gmpCall(id, addr, proc, msg, param, from) && *result) {
        *result = 0;
        if (failId)
            *failId = cls ? cls->id : addr->id;
        if (failNmb)
            *failNmb = cls ? -1 : addr->nmb;
        if (flags & GMPB_STOP)
            return 0;
    }
    return 1;
}

/* @ 0x440b90 */
static int __cdecl cmpPrio(const void *pa, const void *pb)
{
    const GMPADDR *a = *(GMPADDR *const *)pa, *b = *(GMPADDR *const *)pb;
    if (!a || !b)
        return 0;
    if (a->prio != b->prio)
        return a->prio - b->prio;
    return a->index - b->index;
}

/* @ 0x440b20 */
static void sortAddresses(void)
{
    int i, n = 0;
    g_gmp.state &= ~ST_DIRTY;
    memset(g_gmp.sorted, 0, (size_t)g_gmp.cap * sizeof(g_gmp.sorted[0]));
    for (i = 0; i < g_gmp.hi; i++)
        if (g_gmp.slots[i].id)
            g_gmp.sorted[n++] = &g_gmp.slots[i];
    qsort(g_gmp.sorted, (size_t)n, sizeof(g_gmp.sorted[0]), cmpPrio);
}

/* @ 0x440560  returns 0 when a handler returned 0 (its id / number go to failId / failNmb, -1 for a class) */
int gmpBroadcastEx(unsigned id, int msg, void *param, unsigned flags, GMPADDR *from, unsigned *failId,
                   int *failNmb)
{
    int result = 1, i;
    unsigned f = flags;
    if (flags & GMPB_CLASSES) {
        if (!(flags & GMPB_CLASSES_FIRST)) {
            int r = gmpBroadcastEx(id, msg, param, flags & ~(GMPB_CLASSES | GMPB_CLASSES_FIRST), from, failId,
                                   failNmb);
            f = flags | GMPB_NO_ADDR;
            if (!r) {
                result = 0;
                if (flags & GMPB_STOP)
                    return 0;
            }
        }
        for (i = 0; i < g_gmp.nClasses; i++)
            if (!bcastOne(0, &g_gmp.classes[i], NULL, msg, param, f, from, &result, failId, failNmb))
                return 0;
    }
    if (f & GMPB_NO_ADDR)
        return result;
    g_gmp.depth++;
    if (!(f & GMPB_SORTED)) {
        for (i = 0; i < g_gmp.hi; i++)
            if (g_gmp.slots[i].id &&
                !bcastOne(id, NULL, &g_gmp.slots[i], msg, param, f, from, &result, failId, failNmb))
                break;
    } else if ((g_gmp.state & ST_DIRTY) && (g_gmp.depth != 1 || (sortAddresses(), g_gmp.state & ST_DIRTY))) {
        /* nested in another broadcast after addresses came or went: the last sorted list, holes skipped */
        for (i = 0; i < g_gmp.cap; i++)
            if (g_gmp.sorted[i] &&
                !bcastOne(id, NULL, g_gmp.sorted[i], msg, param, f, from, &result, failId, failNmb))
                break;
    } else {
        for (i = 0; i < g_gmp.count; i++)
            if (g_gmp.sorted[i] &&
                !bcastOne(id, NULL, g_gmp.sorted[i], msg, param, f, from, &result, failId, failNmb))
                break;
    }
    g_gmp.depth--;
    return result;
}

/* @ 0x440500 */
int gmpBroadcastId(unsigned id, int msg, void *param, unsigned flags)
{
    return gmpBroadcastEx(id, msg, param, flags, NULL, NULL, NULL);
}

/* @ 0x440530 */
int gmpBroadcast(int msg, void *param, unsigned flags, GMPADDR *from, unsigned *failId, int *failNmb)
{
    return gmpBroadcastEx(0, msg, param, flags, from, failId, failNmb);
}

/* @ 0x4404e0 */
int gmpBroadcastMsg(int msg, void *param, unsigned flags)
{
    return gmpBroadcast(msg, param, flags, NULL, NULL, NULL);
}

static void fillMsg(GMPMSG *e, GMPADDR *addr, int msg, GMPADDR *from)
{
    e->from = from;
    if (!from) {
        e->fromNmb = 0;
        e->fromId = 0;
    } else {
        e->fromId = from->id;
        e->fromNmb = from->nmb;
    }
    e->to = addr;
    e->toId = addr->id;
    e->toNmb = addr->nmb;
    e->msg = msg;
}

/* @ 0x43fde0  delivered by the next gmpCallFrame; size > 0 copies the data (at most gmpInit's dataSize) */
int gmpPostMsg(GMPADDR *addr, int msg, const void *data, int size, GMPADDR *from)
{
    GMPMSG *e;
    int next;
    if (!g_gmp.queueSize)
        return 0;
    if (size > 0 && (!data || g_gmp.dataSize < size))
        return 0;
    if (!isAddr(addr))
        return 0;
    next = (g_gmp.queueTail + 1) % g_gmp.queueSize;
    if (next == g_gmp.queueHead)
        return 0;
    e = &g_gmp.queue[g_gmp.queueTail];
    g_gmp.queueTail = next;
    fillMsg(e, addr, msg, from);
    e->param = (void *)data;
    e->flags = 0;
    if (size > 0) {
        memcpy(e->buf, data, (size_t)size);
        e->param = e->buf;
    }
    return 1;
}

/* @ 0x440340 */
static GMPMSG *timerFind(GMPADDR *addr, int msg)
{
    int i;
    for (i = 0; i < g_gmp.timerHi; i++)
        if (g_gmp.timers[i].to == addr && g_gmp.timers[i].msg == msg)
            return &g_gmp.timers[i];
    return NULL;
}

/* clear a timer entry (the original also clears its buffer pointer) */
static void timerClear(GMPMSG *e)
{
    void *buf = e->buf;
    memset(e, 0, sizeof(*e));
    e->buf = buf;
}

/* the timer count trim of the original: it tests the entry at the count, one past the last one */
static void timerTrim(void)
{
    while (g_gmp.timerHi > 0 && g_gmp.timers[g_gmp.timerHi].msg == 0)
        g_gmp.timerHi--;
}

/* @ 0x43fed0  msg to addr after time seconds; again for the same address and message re-arms it.
 * always: also runs while gmp is idle */
int gmpSetTimer(GMPADDR *addr, int msg, float time, const void *data, int size, GMPADDR *from, int always)
{
    GMPMSG *e;
    int i = 0;
    if (!g_gmp.queueSize)
        return 0;
    if (size > 0 && (!data || g_gmp.dataSize < size))
        return 0;
    if (!isAddr(addr))
        return 0;
    e = timerFind(addr, msg);
    if (!e) {
        for (i = g_gmp.timerFree; i < g_gmp.nTimers; i++)
            if (g_gmp.timers[i].msg == 0) {
                e = &g_gmp.timers[i];
                break;
            }
        if (!e) {
            for (i = 0;; i++) {
                if (i >= g_gmp.timerFree)
                    return 0;
                if (g_gmp.timers[i].msg == 0)
                    break;
            }
            e = &g_gmp.timers[i];
        }
    }
    fillMsg(e, addr, msg, from);
    e->time = time;
    e->param = (void *)data;
    e->flags = always ? TIMER_ALWAYS : 0;
    if (size > 0) {
        memcpy(e->buf, data, (size_t)size);
        e->param = e->buf;
    }
    if (g_gmp.timerHi <= i + 1)
        g_gmp.timerHi = i + 1;
    return 1;
}

/* @ 0x440040 */
int gmpKillTimer(GMPADDR *addr, int msg)
{
    int i;
    if (!isAddr(addr))
        return 0;
    for (i = 0; i < g_gmp.timerHi; i++) {
        GMPMSG *e = &g_gmp.timers[i];
        if (e->to == addr && e->msg == msg) {
            timerClear(e);
            if (i < g_gmp.timerFree)
                g_gmp.timerFree = i;
            timerTrim();
            return 1;
        }
    }
    return 0;
}

/* @ 0x4400e0  forget a destroyed address in the queued messages */
static void postPurge(GMPADDR *addr)
{
    int i;
    if (!g_gmp.queueSize || g_gmp.queueHead == g_gmp.queueTail)
        return;
    i = g_gmp.queueHead;
    do {
        GMPMSG *e = &g_gmp.queue[i];
        if (e->from == addr) {
            e->from = NULL;
            e->fromNmb = 0;
            e->fromId = 0;
        }
        if (e->to == addr) {
            e->to = NULL;
            e->toNmb = 0;
            e->toId = 0;
        }
        i = (i + 1) % g_gmp.queueSize;
    } while (i != g_gmp.queueTail);
}

/* @ 0x440140  forget a destroyed address in the timers (flags 8 / 1 are never set by gmp itself) */
static void timerPurge(GMPADDR *addr)
{
    int i;
    if (!g_gmp.nTimers)
        return;
    for (i = 0; i < g_gmp.timerHi; i++) {
        GMPMSG *e = &g_gmp.timers[i];
        if (e->from == addr) {
            if (!(e->flags & 8)) {
                e->from = NULL;
                e->fromNmb = 0;
                e->fromId = 0;
            } else {
                timerClear(e);
            }
        }
        if (e->to == addr) {
            if (!(e->flags & 1)) {
                timerClear(e);
                if (i < g_gmp.timerFree)
                    g_gmp.timerFree = i;
                timerTrim();
            } else {
                e->to = NULL;
            }
        }
    }
}

/* @ 0x440210 */
static void dispatchPosted(void)
{
    while (g_gmp.queueHead != g_gmp.queueTail) {
        GMPMSG *e = &g_gmp.queue[g_gmp.queueHead];
        if (e->to)
            gmpCall(e->to->id, e->to, NULL, e->msg, e->param, e->from);
        g_gmp.queueHead = (g_gmp.queueHead + 1) % g_gmp.queueSize;
    }
}

/* @ 0x440270 */
static void tickTimers(void)
{
    int i;
    for (i = 0; i < g_gmp.timerHi; i++) {
        GMPMSG *e = &g_gmp.timers[i];
        double t;
        if (!e->toId || (gmpIsGMPIdle() && !(e->flags & TIMER_ALWAYS)))
            continue;
        t = (double)e->time - g_gmp.dt;
        e->time = (float)t;
        if (t >= 0.0)
            continue;
        gmpCall(e->toId, e->to, NULL, e->msg, e->param, e->from);
        timerClear(e);
        if (i < g_gmp.timerFree)
            g_gmp.timerFree = i;
        timerTrim();
    }
}

/* ---- frame ---- */

static float msToDt(unsigned ms)
{
    return (float)((double)ms * (double)0.001f);
}

/* @ 0x4407a0 */
void gmpSetElapsedTime(unsigned ms, float minDt, float maxDt)
{
    g_gmp.dt = msToDt(ms);
    if (g_gmp.dt < minDt)
        g_gmp.dt = minDt;
    if (maxDt < g_gmp.dt)
        g_gmp.dt = maxDt;
}

/* @ 0x440800 */
void gmpCallFrame(unsigned ms, float minDt, float maxDt)
{
    int i;
    if (gmpIsGMPStopped() || g_gmp.depth > 0)
        return;
    if (g_gmp.profile)
        g_gmp.profile(0, NULL, NULL, NULL, NULL, 0, 0);
    if (ms != 0xfffffffeu) {
        g_gmp.dt = ms == 0xffffffffu ? 0.1f : msToDt(ms);
        if (g_gmp.dt < minDt)
            g_gmp.dt = minDt;
        if (maxDt < g_gmp.dt)
            g_gmp.dt = maxDt;
    }
    g_gmp.time += g_gmp.dt;
    g_gmp.frames++;
    g_gmp.fpsTime += g_gmp.dt;
    if (!(g_gmp.frames & 0xf) && g_gmp.fpsTime > 0.001f) {
        g_gmp.fps = (float)(16.0 / g_gmp.fpsTime);
        g_gmp.fpsTime = 0.0f;
    }
    if (g_gmp.queueSize > 0)
        dispatchPosted();
    if (g_gmp.nTimers > 0)
        tickTimers();
    for (i = 0; i < g_gmp.hi; i++)
        if (g_gmp.slots[i].id)
            animStep(&g_gmp.slots[i]);
}

/* ---- system ---- */

/* @ 0x440bd0  nAddr slots, a queue of nQueue posted messages, nTimers timers, dataSize bytes of copied data each */
int gmpInit(int nAddr, int nQueue, int nTimers, int dataSize)
{
    int i;
    if ((g_gmp.state & ST_INIT) || nAddr < 1)
        return 0;
    g_gmp.slots = (GMPADDR *)memCalloc((size_t)nAddr, sizeof(GMPADDR));
    if (g_gmp.slots) {
        g_gmp.sorted = (GMPADDR **)memCalloc((size_t)nAddr, sizeof(GMPADDR *));
        if (g_gmp.sorted && (g_gmp.nmbUsed = (unsigned char *)memCalloc((size_t)(nAddr / 8 + 1), 1)) != NULL) {
            for (i = 0; i < nAddr; i++) {
                g_gmp.slots[i].magic = GMP_MAGIC;
                g_gmp.slots[i].index = i;
            }
            g_gmp.anims = (GMPANIM *)memCalloc(sizeof(GMPANIM), (size_t)nAddr);   /* 0x43ed50 */
            /* timers get one zero entry past the end for the trim of the original, which reads there */
            if (g_gmp.anims &&
                (nQueue < 1 || (g_gmp.queue = (GMPMSG *)memCalloc((size_t)nQueue, sizeof(GMPMSG))) != NULL) &&
                (nTimers < 1 || (g_gmp.timers = (GMPMSG *)memCalloc((size_t)nTimers + 1, sizeof(GMPMSG))) != NULL)) {
                if (dataSize >= 1) {
                    g_gmp.data = (unsigned char *)memCalloc((size_t)dataSize, (size_t)(nQueue + nTimers));
                    if (!g_gmp.data)
                        goto fail;
                    for (i = 0; i < nQueue; i++)
                        g_gmp.queue[i].buf = g_gmp.data + (size_t)i * dataSize;
                    for (i = 0; i < nTimers; i++)
                        g_gmp.timers[i].buf = g_gmp.data + (size_t)(nQueue + i) * dataSize;
                }
                g_gmp.idle = 0;
                g_gmp.nTimers = nTimers;
                g_gmp.time = 0.0f;
                g_gmp.frames = 0;
                g_gmp.stopped = 0;
                g_gmp.dt = 0.1f;
                g_gmp.state = ST_INIT;
                g_gmp.queueSize = nQueue;
                g_gmp.count = 0;
                g_gmp.cap = nAddr;
                g_gmp.dataSize = dataSize;
                g_gmp.fps = 0.0f;
                return 1;
            }
        }
fail:
        memFree(g_gmp.slots);
        g_gmp.slots = NULL;
    }
    memFree(g_gmp.sorted);
    g_gmp.sorted = NULL;
    memFree(g_gmp.data);
    g_gmp.data = NULL;
    memFree(g_gmp.nmbUsed);
    g_gmp.nmbUsed = NULL;
    memFree(g_gmp.queue);
    g_gmp.queue = NULL;
    memFree(g_gmp.timers);
    g_gmp.timers = NULL;
    return 0;
}

/* @ 0x440e80  returns 0 when addresses were still alive (they get GMP_DESTROY) */
int gmpTerm(void)
{
    int r = 1, i;
    if (!(g_gmp.state & ST_INIT))
        return 0;
    for (i = 0; i < g_gmp.cap; i++)
        if (g_gmp.slots[i].id) {
            r = 0;
            gmpDestroyAddressPtr(&g_gmp.slots[i]);
        }
    memFree(g_gmp.anims);   /* 0x43ed70 */
    g_gmp.anims = NULL;
    memFree(g_gmp.slots);
    g_gmp.slots = NULL;
    memFree(g_gmp.sorted);
    g_gmp.sorted = NULL;
    memFree(g_gmp.data);
    g_gmp.data = NULL;
    memFree(g_gmp.nmbUsed);
    g_gmp.nmbUsed = NULL;
    memFree(g_gmp.queue);
    g_gmp.queue = NULL;
    memFree(g_gmp.timers);
    g_gmp.timers = NULL;
    memFree(g_gmp.classes);
    g_gmp.classes = NULL;
    g_gmp.state = 0;
    return r;
}

/* @ 0x440e40 */
int gmpVersion(void)
{
    return 0x3000;
}

/* @ 0x440e50  FourCC to text, out has 5 bytes */
void gmpID2Str(unsigned id, char *out)
{
    if (!out)
        return;
    out[4] = 0;
    out[3] = (char)id;
    out[0] = (char)(id >> 24);
    out[1] = (char)(id >> 16);
    out[2] = (char)(id >> 8);
}

/* @ 0x440f90 */
void gmpRegisterProfileCB(GMPPROFILEPROC cb)
{
    g_gmp.profile = cb;
}

/* @ 0x441230 */
GMPPREPROC gmpSetPreProc(GMPPREPROC proc)
{
    GMPPREPROC old = g_gmp.preProc;
    if (!(g_gmp.state & ST_INIT))
        return NULL;
    g_gmp.preProc = proc;
    return old;
}

/* @ 0x441250 */
GMPPOSTPROC gmpSetPostProc(GMPPOSTPROC proc)
{
    GMPPOSTPROC old = g_gmp.postProc;
    if (!(g_gmp.state & ST_INIT))
        return NULL;
    g_gmp.postProc = proc;
    return old;
}

/* @ 0x441270 */
GMPERRPROC gmpRegisterErrorProc(GMPERRPROC proc)
{
    GMPERRPROC old = g_gmp.errProc;
    if (!(g_gmp.state & ST_INIT))
        return NULL;
    g_gmp.errProc = proc;
    return old;
}

/* @ 0x441290  called by a handler: no post procedure for this call */
void gmpDisablePostProc(void)
{
    if (g_gmp.state & ST_INIT)
        g_gmp.state |= ST_NOPOST;
}

/* @ 0x4412b0 */
int gmpIsSystemMessage(int msg, void *a, void *b, void *c, void *d, void *e)
{
    if (!g_gmp.preProc)
        return 0;
    return g_gmp.preProc(msg, a, b, c, d, e);
}

/* @ 0x441170 */
void gmpStopGMP(void)
{
    if (!(g_gmp.state & ST_INIT))
        return;
    if (g_gmp.stopped == 0)
        gmpBroadcast(GMP_SYSTEM_STOP, NULL, GMPB_CLASSES, NULL, NULL, NULL);
    g_gmp.stopped++;
}

/* @ 0x4411a0 */
void gmpResumeGMP(void)
{
    if ((g_gmp.state & ST_INIT) && g_gmp.stopped != 0 && --g_gmp.stopped == 0)
        gmpBroadcast(GMP_SYSTEM_RESUME, NULL, GMPB_CLASSES, NULL, NULL, NULL);
}

/* @ 0x4411d0 */
int gmpIsGMPStopped(void)
{
    return g_gmp.stopped != 0;
}

/* @ 0x4411e0 */
void gmpSetGMPIdle(void)
{
    if (g_gmp.state & ST_INIT)
        g_gmp.idle++;
}

/* @ 0x4411f0 */
void gmpClearGMPIdle(void)
{
    if ((g_gmp.state & ST_INIT) && g_gmp.idle != 0)
        g_gmp.idle--;
}

/* @ 0x441210  idle: timers and animations without their "always" flag wait */
int gmpIsGMPIdle(void)
{
    if (!(g_gmp.state & ST_INIT))
        return 0;
    return g_gmp.idle != 0;
}

/* ---- classes ---- */

/* @ 0x440fa0 */
int gmpInitClasses(int n)
{
    if (!(g_gmp.state & ST_INIT) || g_gmp.classCap > 0 || n < 1)
        return 0;
    g_gmp.classes = (GMPCLASS *)memCalloc((size_t)n, sizeof(GMPCLASS));
    if (!g_gmp.classes)
        return 0;
    g_gmp.classCap = n;
    return 1;
}

/* @ 0x440ff0 */
int gmpRegisterClass(unsigned id, const char *name, GMPPROC proc, int prio)
{
    GMPCLASS *c;
    if (!(g_gmp.state & ST_INIT) || !name || !proc || g_gmp.nClasses >= g_gmp.classCap)
        return 0;
    if (gmpFindClassName(name, 0))
        return 0;
    c = &g_gmp.classes[g_gmp.nClasses];
    strncpy(c->name, name, 0x1f);
    c->id = id;
    c->proc = proc;
    c->prio = prio;
    g_gmp.nClasses++;
    return 1;
}

static int upper(int ch)
{
    return ch >= 'a' && ch <= 'z' ? ch - 0x20 : ch;
}

/* @ 0x4412e0  mode 1: case sensitive; 2: the name may stop where the query has a space; 4: either may be a
 * prefix of the other up to a space or the end */
static int classNameMatch(const char *a, const char *b, unsigned mode)
{
    int i = 0;
    for (;;) {
        int eq = (mode & 1) ? a[i] == b[i] : upper((unsigned char)b[i]) == upper((unsigned char)a[i]);
        if (!eq)
            break;
        if (a[i] == 0)
            return 1;
        i++;
    }
    if (a[i] == 0)
        return b[i] == ' ' ? (mode & 6) != 0 : (int)(mode >> 2 & 1);
    if (a[i] == ' ' && b[i] == 0)
        return (int)(mode >> 2 & 1);
    return 0;
}

/* @ 0x4410c0 */
GMPCLASS *gmpFindClassName(const char *name, unsigned mode)
{
    int i;
    if (!(g_gmp.state & ST_INIT) || !name || !*name)
        return NULL;
    for (i = 0; i < g_gmp.nClasses; i++)
        if (classNameMatch(g_gmp.classes[i].name, name, mode))
            return &g_gmp.classes[i];
    return NULL;
}

/* @ 0x441130 */
GMPCLASS *gmpFindClassID(unsigned id)
{
    int i;
    for (i = 0; i < g_gmp.nClasses; i++)
        if (g_gmp.classes[i].id == id)
            return &g_gmp.classes[i];
    return NULL;
}

/* ---- groups ---- */

/* @ 0x43f030  a group with its own '&DLG' address (user data = the group), which gets GMP_INIT_DIALOG */
GMPGROUP *gmpGroupCreate(int cap, unsigned flags, GMPPROC proc, void *createParam, void *user, int prio)
{
    GMPGROUP *g = (GMPGROUP *)memCalloc(1, sizeof(GMPGROUP));
    GMPADDR *a;
    if (!g)
        return NULL;
    g->magic = GMP_MAGIC;
    g->cap = cap;
    g->count = 0;
    g->user = user;
    if (cap) {
        g->items = (GMPADDR **)memCalloc((size_t)cap, sizeof(GMPADDR *));
        if (cap < 0 || !g->items)
            goto fail;
    }
    a = gmpCreateAddress(GMP_ID_DLG, gmpGetFreeNmb(GMP_ID_DLG), flags, proc, g, prio);
    if (!a)
        goto fail;
    g->addr = a;
    if (gmpCall(GMP_ID_DLG, a, proc, GMP_INIT_DIALOG, createParam, NULL))
        return g;
    gmpDestroyAddressPtr(a);
fail:
    memFree(g->items);
    g->items = NULL;
    memFree(g);
    return NULL;
}

/* @ 0x43f110  GMP_TERM_DIALOG, release (or destroy) the members, destroy the group's address */
int gmpGroupDestroy(GMPGROUP *g, int destroyMembers)
{
    int i;
    if (!isAddr(g))
        return 0;
    gmpCall(GMP_ID_DLG, g->addr, NULL, GMP_TERM_DIALOG, NULL, NULL);
    for (i = 0; i < g->count; i++) {
        GMPADDR *m = g->items[i];
        if (m) {
            m->group = NULL;
            if (destroyMembers)
                gmpDestroyAddressPtr(g->items[i]);
            g->items[i] = NULL;
        }
    }
    gmpDestroyAddressPtr(g->addr);
    memFree(g->items);
    g->items = NULL;
    memFree(g);
    return 1;
}

/* @ 0x43f1c0 */
int gmpGroupAdd(GMPGROUP *g, GMPADDR *addr)
{
    int n;
    if (!isAddr(g) || !checkAddress(addr, GMPE_GROUP_ADD, 0, g, NULL) || addr->group)
        return 0;
    n = g->count;
    if (g->cap <= n) {
        GMPADDR **p = (GMPADDR **)memRealloc(g->items, (size_t)(n + 10) * sizeof(GMPADDR *));
        if (n + 10 != 0 && !p)
            return 0;
        g->items = p;
        n = g->count;
        g->cap = n + 10;
    }
    g->items[n] = addr;
    addr->group = g;
    g->count++;
    return 1;
}

/* @ 0x43f250  a visible member; nmb -1 takes the first free number from the slot count up */
GMPADDR *gmpGroupCreateMember(GMPGROUP *g, unsigned id, int nmb, unsigned flags)
{
    GMPADDR *a;
    unsigned u;
    if (!isAddr(g))
        return NULL;
    if (nmb == -1)
        for (u = 0; u < (unsigned)g_gmp.cap; u++) {
            int n = g_gmp.cap + (int)u;
            if (!gmpGroupFind(g, 0, n) && !gmpFindAddress(id, n)) {
                nmb = n;
                break;
            }
        }
    a = gmpCreateAddress(id, nmb, flags, NULL, NULL, -1);
    if (!a)
        return NULL;
    a->flags |= GMPA_VISIBLE;
    if (gmpGroupAdd(g, a))
        return a;
    gmpDestroyAddressPtr(a);
    return NULL;
}

/* @ 0x43f310  by number (id 0: any id), or with nmb -1 the first member with the id */
GMPADDR *gmpGroupFind(GMPGROUP *g, unsigned id, int nmb)
{
    int i;
    if (!isAddr(g))
        return NULL;
    if (nmb == -1) {
        if (!id)
            return NULL;
        for (i = 0; i < g->count; i++)
            if (g->items[i] && g->items[i]->id == id)
                return g->items[i];
        return NULL;
    }
    for (i = 0; i < g->count; i++) {
        GMPADDR *m = g->items[i];
        if (m && m->nmb == nmb && (!id || id == m->id))
            return m;
    }
    return NULL;
}

/* @ 0x43f3a0 */
int gmpGroupSetFocus(GMPGROUP *g, GMPADDR *addr)
{
    if (!isAddr(g))
        return 0;
    if (g->focus == addr)
        return 1;
    if (g->focus) {
        gmpSendMsg(g->focus, GMP_LOST_GROUP_FOCUS, NULL, g->addr);
        if (g->focus)       /* the original re-reads the focus here without a check */
            g->focus->flags &= ~GMPA_FOCUSED;
    }
    g->focus = addr;
    if (addr) {
        gmpSendMsg(addr, GMP_GOT_GROUP_FOCUS, NULL, g->addr);
        addr->flags |= GMPA_FOCUSED;
    }
    return 1;
}

/* @ 0x43f420 */
int gmpGroupSetFocusId(GMPGROUP *g, unsigned id, int nmb)
{
    return gmpGroupSetFocus(g, gmpGroupFind(g, id, nmb));
}

/* @ 0x43f4b0 */
GMPADDR *gmpGroupGetFocus(GMPGROUP *g, unsigned *id, int *nmb)
{
    if (!isAddr(g) || !g->focus)
        return NULL;
    if (id)
        *id = g->focus->id;
    if (nmb)
        *nmb = g->focus->nmb;
    return g->focus;
}

/* @ 0x43f4f0  to the group's own address */
int gmpGroupSendMsg(GMPGROUP *g, int msg, void *param, GMPADDR *from)
{
    if (!isAddr(g))
        return 0;
    return gmpCall(GMP_ID_DLG, g->addr, NULL, msg, param, from);
}

/* @ 0x43f5a0  switching it off also moves the group focus on */
int gmpGroupSetSelectable(GMPGROUP *g, GMPADDR *addr, int on)
{
    int was = 0;
    if (!g || !addr || gmpGetGroup(addr) != g)
        return 0;
    if (!on) {
        if (addr->magic == GMP_MAGIC && (addr->flags & GMPA_SELECTABLE)) {
            was = 1;
            addr->flags &= ~GMPA_SELECTABLE;
        }
        if (g->focus == addr)
            gmpGroupSetFocus(g, gmpGroupNext(g, g->focus));
        if (!was)
            return 1;
    } else if (addr->magic == GMP_MAGIC) {
        if (addr->flags & GMPA_SELECTABLE)
            return 1;
        addr->flags |= GMPA_SELECTABLE;
    }
    gmpSendMsg(addr, GMP_SELECTABLE, NULL, g->addr);
    return 1;
}

static int canFocus(const GMPADDR *m)
{
    return m && !(m->flags & GMPA_DISABLED) && (m->flags & GMPA_VISIBLE) && (m->flags & GMPA_SELECTABLE);
}

/* @ 0x43f660  next member after addr that can take the focus (addr itself if none) */
GMPADDR *gmpGroupNext(GMPGROUP *g, GMPADDR *addr)
{
    int start = 0, n, k;
    if (!isAddr(g))
        return NULL;
    if (addr)
        for (k = 0; k < g->count; k++)
            if (g->items[k] == addr) {
                start = k + 1;
                break;
            }
    n = g->count;
    for (k = 0; k < n; k++) {
        GMPADDR *m = g->items[(k + start) % n];
        if (canFocus(m))
            return m;
    }
    return addr;
}

/* @ 0x43f6f0  previous member before addr that can take the focus (addr itself if none) */
GMPADDR *gmpGroupPrev(GMPGROUP *g, GMPADDR *addr)
{
    int start = 0, n, k;
    if (!isAddr(g))
        return NULL;
    n = g->count;
    if (!addr) {
        start = n - 1;
    } else {
        for (k = 0; k < n; k++)
            if (g->items[k] == addr) {
                start = n - 1 + k;
                break;
            }
    }
    start += n;
    for (k = 0; k < n; k++, start--) {
        GMPADDR *m = g->items[start % n];
        if (canFocus(m))
            return m;
    }
    return addr;
}

/* @ 0x43f780  flags 2: only the focused member (then the group address if it returns 0), else every member
 * (flags 1: visible ones) and then the group address */
int gmpGroupBroadcast(GMPGROUP *g, int msg, void *param, unsigned flags, GMPADDR *from)
{
    int i;
    if (!isAddr(g))
        return 0;
    if (!(flags & 2)) {
        for (i = 0; i < g->count; i++) {
            GMPADDR *m = g->items[i];
            if (m && (!(flags & 1) || (m->flags & GMPA_VISIBLE)))
                gmpCall(m->id, m, m->proc, msg, param, from);
        }
        return gmpCall(GMP_ID_DLG, g->addr, NULL, msg, param, from) != 0;
    }
    if (g->focus && gmpCall(g->focus->id, g->focus, g->focus->proc, msg, param, from))
        return 1;
    return gmpCall(GMP_ID_DLG, g->addr, NULL, msg, param, from);
}

static int inRect(GMPADDR *a, const float *pt)
{
    float r[4];
    return gmpGetRect(a, r) && r[0] <= pt[0] && pt[0] <= r[2] && r[1] <= pt[1] && pt[1] <= r[3];
}

/* @ 0x43f870  the member (or the group address) under pt; g NULL: the top screen */
GMPADDR *gmpGroupHitTest(GMPGROUP *g, const float *pt, int selectable)
{
    int i;
    if (!g && !(g = gmpGetTopScreen()))
        return NULL;
    if (!g->addr || !gmpIsVisible(g->addr))
        return NULL;
    for (i = 0; i < g->count; i++) {
        GMPADDR *m = g->items[i];
        if (!m || !gmpIsVisible(m))
            continue;
        if (isAddr(m) && (m->flags & GMPA_DISABLED))
            continue;
        if (selectable && !(isAddr(m) && (m->flags & GMPA_SELECTABLE)))
            continue;
        if (inRect(m, pt))
            return g->items[i];
    }
    if (inRect(g->addr, pt))
        return g->addr;
    return NULL;
}

/* @ 0x43f9e0 */
int gmpGroupBusy(GMPGROUP *g)
{
    if (!g || !g->addr)
        return 0;
    g->busy++;
    return 1;
}

/* @ 0x43fa00 */
int gmpGroupUnbusy(GMPGROUP *g)
{
    if (!g || !g->addr || !g->busy)
        return 0;
    g->busy--;
    return 1;
}

/* @ 0x43fa30 */
int gmpGroupIsBusy(GMPGROUP *g)
{
    if (!g || !g->addr)
        return 0;
    return g->busy > 0;
}

/* ---- screen stack ---- */

/* @ 0x43fa50  a dialog group (capacity 50, priority = stack depth) on top of the screen stack; it gets focus
 * slot 0 and GMP_SCREEN_TOP */
GMPGROUP *gmpPushScreen(GMPPROC proc, void *param, unsigned flags)
{
    GMPGROUP *g;
    int i;
    if (g_gmp.nScreens > 99 && !(flags & GMPS_NO_STACK))
        return NULL;
    g = gmpGroupCreate(50, 0, proc, param, NULL, g_gmp.nScreens);
    if (!g || (flags & GMPS_NO_STACK))
        return g;
    g->flags = flags;
    g_gmp.screens[g_gmp.nScreens] = g;
    if (flags & GMPS_HIDE_BELOW)
        for (i = 0; i < g_gmp.nScreens; i++)
            gmpShowAddress(g_gmp.screens[i]->addr, 0);
    if (flags & GMPS_IDLE)
        gmpSetGMPIdle();
    g_gmp.nScreens++;
    gmpSetFocus(g->addr, 0, NULL);
    gmpSendMsg(g->addr, GMP_SCREEN_TOP, NULL, NULL);
    return g;
}

/* @ 0x43fb20 */
GMPGROUP *gmpGetTopScreen(void)
{
    if (g_gmp.nScreens == 0)
        return NULL;
    return g_gmp.screens[g_gmp.nScreens - 1];
}

/* @ 0x43fb40  pop: g must be the top (NULL: the top); the new top is shown, gets focus slot 0 and (notify)
 * a posted GMP_SCREEN_TOP. Then the group is destroyed. */
int gmpPopScreen(GMPGROUP *g, int destroyMembers, int pop, int notify)
{
    if (pop) {
        if (g_gmp.nScreens == 0)
            return 0;
        if (!g)
            g = g_gmp.screens[g_gmp.nScreens - 1];
        else if (g != g_gmp.screens[g_gmp.nScreens - 1])
            return 0;
        g_gmp.nScreens--;
        g_gmp.screens[g_gmp.nScreens] = NULL;
        if (g->flags & GMPS_IDLE)
            gmpClearGMPIdle();
        if (g_gmp.nScreens > 0) {
            gmpShowAddress(g_gmp.screens[g_gmp.nScreens - 1]->addr, 1);
            if (notify)
                gmpPostMsg(g_gmp.screens[g_gmp.nScreens - 1]->addr, GMP_SCREEN_TOP, NULL, 0, NULL);
            gmpSetFocus(g_gmp.screens[g_gmp.nScreens - 1]->addr, 0, NULL);
        }
    }
    gmpGroupDestroy(g, destroyMembers);
    return 1;
}

/* @ 0x43fc20  ask the screens from the top down to close (GMP_SCREEN_CLOSE) until one stays; all = 0 also
 * stops at a GMPS_KEEP screen */
void gmpCloseScreens(int all)
{
    while (g_gmp.nScreens > 0) {
        int top = g_gmp.nScreens - 1;
        if (((g_gmp.screens[top]->flags & GMPS_KEEP) && !all) ||
            !gmpGroupSendMsg(g_gmp.screens[top], GMP_SCREEN_CLOSE, NULL, NULL))
            return;
        if (top != g_gmp.nScreens)
            return;
    }
}

/* @ 0x43fc70  default procedure of the dialog addresses (user data = the group) */
int gmpGroupDefProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    GMPADDR *f;
    (void)from;
    (void)param;
    if ((unsigned)msg >= 100)
        return 1;
    if (!isAddr(g))
        return 0;
    switch (msg) {
    case GMP_CREATE:
        gmpShowAddress(self, 1);
        return 1;
    case GMP_TIMER:
        if (g->timerMsg) {
            double t = (double)g->timer - g_gmp.dt;
            g->timer = (float)t;
            if (!(t > 0.0)) {
                int m;
                if (g->timerBusy)
                    gmpGroupUnbusy(g);
                m = g->timerMsg;
                g->timerMsg = 0;
                gmpSendMsg(self, m, g->timerParam, self);
                return 1;
            }
        }
        break;
    case GMP_SET_FOCUS:
        f = gmpGroupGetFocus(g, NULL, NULL);
        if (!f)
            f = gmpGroupNext(g, NULL);
        gmpGroupSetFocus(g, f);
        break;
    case GMP_INIT_DIALOG:
        gmpSetFocus(self, 0, NULL);
        return 1;
    case GMP_RENDER:
        if (gmpIsVisible(self)) {
            gmpGroupBroadcast(g, GMP_RENDER_ITEM, NULL, 1, NULL);
            return 1;
        }
        break;
    case GMP_SCREEN_CLOSE:
        gmpPopScreen(g, 1, 1, 0);
        return 1;
    }
    return 1;
}
