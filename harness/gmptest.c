/* Behaviour test of the gmp message system (src\gmp\gmp.c) against the original code in the mapped RCCARS.exe.
 * The same random scenario runs once on each: addresses, classes, sends, broadcasts with every flag, posted
 * messages, timers, frames, focus slots, animations, groups and the screen stack. The handlers do nested work
 * (post, timers, create, destroy, broadcast) and refuse some messages. Every handler, profile, post-procedure and
 * error call, every API result and a hash of the whole module state after every step are logged in normalized
 * form (addresses as slot numbers, groups by creation order) and the two logs must be identical.
 * The 32-bit structures have the original layout, so the original's state is read through the same types. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "peload.h"
#include "rc_base.h"
#include "gmp.h"

typedef struct API {
    const char *name;
    int (__cdecl *init)(int, int, int, int);
    int (__cdecl *term)(void);
    int (__cdecl *initClasses)(int);
    int (__cdecl *registerClass)(unsigned, const char *, GMPPROC, int);
    GMPCLASS *(__cdecl *findClassName)(const char *, unsigned);
    GMPCLASS *(__cdecl *findClassID)(unsigned);
    GMPADDR *(__cdecl *create)(unsigned, int, unsigned, GMPPROC, void *, int);
    GMPADDR *(__cdecl *createParam)(unsigned, int, unsigned, GMPPROC, void *, void *, int);
    void (__cdecl *destroyId)(unsigned, int);
    int (__cdecl *destroy)(GMPADDR *);
    int (__cdecl *getFreeNmb)(unsigned);
    GMPADDR *(__cdecl *find)(unsigned, int);
    GMPADDR *(__cdecl *getNext)(GMPADDR *, unsigned *, int *);
    int (__cdecl *setUserData)(GMPADDR *, void *);
    int (__cdecl *setFocus)(GMPADDR *, int, void *);
    GMPADDR *(__cdecl *getFocus)(int);
    int (__cdecl *show)(GMPADDR *, int);
    int (__cdecl *setRect)(GMPADDR *, const float *);
    int (__cdecl *getRect)(GMPADDR *, float *);
    int (__cdecl *setColor)(GMPADDR *, unsigned);
    unsigned (__cdecl *getColor)(GMPADDR *);
    int (__cdecl *stopRectAnim)(GMPADDR *);
    int (__cdecl *animColor)(GMPADDR *, int, int, int, float, int, int);
    int (__cdecl *stopColorAnim)(GMPADDR *);
    int (__cdecl *isVisible)(GMPADDR *);
    GMPGROUP *(__cdecl *getGroup)(GMPADDR *);
    int (__cdecl *send)(GMPADDR *, int, void *, GMPADDR *);
    int (__cdecl *sendId)(unsigned, int, int, void *, GMPADDR *);
    int (__cdecl *bcastEx)(unsigned, int, void *, unsigned, GMPADDR *, unsigned *, int *);
    int (__cdecl *bcastId)(unsigned, int, void *, unsigned);
    int (__cdecl *bcast)(int, void *, unsigned, GMPADDR *, unsigned *, int *);
    int (__cdecl *bcastMsg)(int, void *, unsigned);
    int (__cdecl *post)(GMPADDR *, int, const void *, int, GMPADDR *);
    int (__cdecl *setTimer)(GMPADDR *, int, float, const void *, int, GMPADDR *, int);
    int (__cdecl *killTimer)(GMPADDR *, int);
    GMPGROUP *(__cdecl *grpCreate)(int, unsigned, GMPPROC, void *, void *, int);
    int (__cdecl *grpDestroy)(GMPGROUP *, int);
    int (__cdecl *grpAdd)(GMPGROUP *, GMPADDR *);
    GMPADDR *(__cdecl *grpCreateMember)(GMPGROUP *, unsigned, int, unsigned);
    GMPADDR *(__cdecl *grpFind)(GMPGROUP *, unsigned, int);
    int (__cdecl *grpSetFocus)(GMPGROUP *, GMPADDR *);
    int (__cdecl *grpSetFocusId)(GMPGROUP *, unsigned, int);
    GMPADDR *(__cdecl *grpGetFocus)(GMPGROUP *, unsigned *, int *);
    int (__cdecl *grpSend)(GMPGROUP *, int, void *, GMPADDR *);
    int (__cdecl *grpSetSelectable)(GMPGROUP *, GMPADDR *, int);
    GMPADDR *(__cdecl *grpNext)(GMPGROUP *, GMPADDR *);
    GMPADDR *(__cdecl *grpPrev)(GMPGROUP *, GMPADDR *);
    int (__cdecl *grpBcast)(GMPGROUP *, int, void *, unsigned, GMPADDR *);
    GMPADDR *(__cdecl *grpHitTest)(GMPGROUP *, const float *, int);
    int (__cdecl *grpBusy)(GMPGROUP *);
    int (__cdecl *grpUnbusy)(GMPGROUP *);
    int (__cdecl *grpIsBusy)(GMPGROUP *);
    GMPGROUP *(__cdecl *pushScreen)(GMPPROC, void *, unsigned);
    GMPGROUP *(__cdecl *topScreen)(void);
    int (__cdecl *popScreen)(GMPGROUP *, int, int, int);
    void (__cdecl *closeScreens)(int);
    GMPPROC grpDefProc;
    void (__cdecl *callFrame)(unsigned, float, float);
    void (__cdecl *setElapsed)(unsigned, float, float);
    void (__cdecl *stop)(void);
    void (__cdecl *resume)(void);
    int (__cdecl *isStopped)(void);
    void (__cdecl *setIdle)(void);
    void (__cdecl *clearIdle)(void);
    int (__cdecl *isIdle)(void);
    GMPPREPROC (__cdecl *setPreProc)(GMPPREPROC);
    GMPPOSTPROC (__cdecl *setPostProc)(GMPPOSTPROC);
    GMPERRPROC (__cdecl *setErrProc)(GMPERRPROC);
    void (__cdecl *disablePost)(void);
    int (__cdecl *isSysMsg)(int, void *, void *, void *, void *, void *);
    void (__cdecl *setProfile)(GMPPROFILEPROC);
    void (__cdecl *id2str)(unsigned, char *);
    int (__cdecl *version)(void);
    void (*snap)(GMPSTATE *);
    void (*reset)(void);
} API;

static void snapOrig(GMPSTATE *s)
{
    memset(s, 0, sizeof(*s));
    s->cacheAddr = ORIG(GMPADDR *, 0x710cb0);
    s->cacheId = ORIG(unsigned, 0x710cac);
    s->cacheNmb = ORIG(int, 0x710ca8);
    s->freeHint = ORIG(int, 0x710cb4);
    s->hi = ORIG(int, 0x710cb8);
    memcpy(s->focus, ORIG_PTR(void, 0x710cbc), sizeof(s->focus));
    s->anims = ORIG(GMPANIM *, 0x710cfc);
    memcpy(s->screens, ORIG_PTR(void, 0x710d00), sizeof(s->screens));
    s->nScreens = ORIG(int, 0x710e90);
    s->timerFree = ORIG(int, 0x710e94);
    s->queueHead = ORIG(int, 0x710e98);
    s->timerHi = ORIG(int, 0x710e9c);
    s->queueTail = ORIG(int, 0x710ea0);
    s->depth = ORIG(int, 0x710ea4);
    s->fpsTime = ORIG(float, 0x710ea8);
    s->slots = ORIG(GMPADDR *, 0x710eac);
    s->nmbUsed = ORIG(unsigned char *, 0x710eb0);
    s->idle = ORIG(int, 0x710eb4);
    s->nTimers = ORIG(int, 0x710eb8);
    s->time = ORIG(float, 0x710ebc);
    s->profile = ORIG(GMPPROFILEPROC, 0x710ec0);
    s->frames = ORIG(unsigned, 0x710ec4);
    s->classCap = ORIG(int, 0x710ec8);
    s->errProc = ORIG(GMPERRPROC, 0x710ecc);
    s->sorted = ORIG(GMPADDR **, 0x710ed0);
    s->stopped = ORIG(int, 0x710ed4);
    s->dt = ORIG(float, 0x710ed8);
    s->state = ORIG(unsigned, 0x710edc);
    s->postProc = ORIG(GMPPOSTPROC, 0x710ee0);
    s->classes = ORIG(GMPCLASS *, 0x710ee4);
    s->queueSize = ORIG(int, 0x710ee8);
    s->nClasses = ORIG(int, 0x710eec);
    s->count = ORIG(int, 0x710ef0);
    s->preProc = ORIG(GMPPREPROC, 0x710ef4);
    s->queue = ORIG(GMPMSG *, 0x710ef8);
    s->timers = ORIG(GMPMSG *, 0x710efc);
    s->cap = ORIG(int, 0x710f00);
    s->dataSize = ORIG(int, 0x710f04);
    s->data = ORIG(unsigned char *, 0x710f08);
    s->fps = ORIG(float, 0x710f0c);
}

static void resetOrig(void)
{
    memset(ORIG_PTR(void, 0x710c9c), 0, 0x710f10 - 0x710c9c);
}

static void snapOurs(GMPSTATE *s)
{
    *s = g_gmp;
}

#define F(addr) ((void *)(uintptr_t)(addr))
static API s_orig, s_ours;

static void apiInit(void)
{
    void **o = (void **)&s_orig.init;
    static const uint32_t addrs[] = {
        0x440bd0, 0x440e80, 0x440fa0, 0x440ff0, 0x4410c0, 0x441130, 0x43e2c0, 0x43e300, 0x43e4c0, 0x43e4f0,
        0x43e650, 0x43e730, 0x43e7b0, 0x43e810, 0x43e850, 0x43e950, 0x43eac0, 0x43eb10, 0x43eb60, 0x43eba0,
        0x43ebe0, 0x43ebf0, 0x43ec10, 0x43ed30, 0x43f550, 0x43f530, 0x440420, 0x440390, 0x440560, 0x440500,
        0x440530, 0x4404e0, 0x43fde0, 0x43fed0, 0x440040, 0x43f030, 0x43f110, 0x43f1c0, 0x43f250, 0x43f310,
        0x43f3a0, 0x43f420, 0x43f4b0, 0x43f4f0, 0x43f5a0, 0x43f660, 0x43f6f0, 0x43f780, 0x43f870, 0x43f9e0,
        0x43fa00, 0x43fa30, 0x43fa50, 0x43fb20, 0x43fb40, 0x43fc20, 0x43fc70, 0x440800, 0x4407a0, 0x441170,
        0x4411a0, 0x4411d0, 0x4411e0, 0x4411f0, 0x441210, 0x441230, 0x441250, 0x441270, 0x441290, 0x4412b0,
        0x440f90, 0x440e50, 0x440e40};
    size_t i;
    s_orig.name = "original";
    for (i = 0; i < sizeof(addrs) / sizeof(addrs[0]); i++)
        o[i] = F(addrs[i]);
    s_orig.snap = snapOrig;
    s_orig.reset = resetOrig;

    s_ours.name = "rebuild";
    s_ours.init = gmpInit; s_ours.term = gmpTerm; s_ours.initClasses = gmpInitClasses;
    s_ours.registerClass = gmpRegisterClass; s_ours.findClassName = gmpFindClassName;
    s_ours.findClassID = gmpFindClassID; s_ours.create = gmpCreateAddress;
    s_ours.createParam = gmpCreateAddressParam; s_ours.destroyId = gmpDestroyAddress;
    s_ours.destroy = gmpDestroyAddressPtr; s_ours.getFreeNmb = gmpGetFreeNmb; s_ours.find = gmpFindAddress;
    s_ours.getNext = gmpGetNextAddress; s_ours.setUserData = gmpSetUserData; s_ours.setFocus = gmpSetFocus;
    s_ours.getFocus = gmpGetFocus; s_ours.show = gmpShowAddress; s_ours.setRect = gmpSetRect;
    s_ours.getRect = gmpGetRect; s_ours.setColor = gmpSetColor; s_ours.getColor = gmpGetColor;
    s_ours.stopRectAnim = gmpStopRectAnim; s_ours.animColor = gmpAnimColor;
    s_ours.stopColorAnim = gmpStopColorAnim; s_ours.isVisible = gmpIsVisible; s_ours.getGroup = gmpGetGroup;
    s_ours.send = gmpSendMsg; s_ours.sendId = gmpSendMsgId; s_ours.bcastEx = gmpBroadcastEx;
    s_ours.bcastId = gmpBroadcastId; s_ours.bcast = gmpBroadcast; s_ours.bcastMsg = gmpBroadcastMsg;
    s_ours.post = gmpPostMsg; s_ours.setTimer = gmpSetTimer; s_ours.killTimer = gmpKillTimer;
    s_ours.grpCreate = gmpGroupCreate; s_ours.grpDestroy = gmpGroupDestroy; s_ours.grpAdd = gmpGroupAdd;
    s_ours.grpCreateMember = gmpGroupCreateMember; s_ours.grpFind = gmpGroupFind;
    s_ours.grpSetFocus = gmpGroupSetFocus; s_ours.grpSetFocusId = gmpGroupSetFocusId;
    s_ours.grpGetFocus = gmpGroupGetFocus; s_ours.grpSend = gmpGroupSendMsg;
    s_ours.grpSetSelectable = gmpGroupSetSelectable; s_ours.grpNext = gmpGroupNext;
    s_ours.grpPrev = gmpGroupPrev; s_ours.grpBcast = gmpGroupBroadcast; s_ours.grpHitTest = gmpGroupHitTest;
    s_ours.grpBusy = gmpGroupBusy; s_ours.grpUnbusy = gmpGroupUnbusy; s_ours.grpIsBusy = gmpGroupIsBusy;
    s_ours.pushScreen = gmpPushScreen; s_ours.topScreen = gmpGetTopScreen; s_ours.popScreen = gmpPopScreen;
    s_ours.closeScreens = gmpCloseScreens; s_ours.grpDefProc = gmpGroupDefProc;
    s_ours.callFrame = gmpCallFrame; s_ours.setElapsed = gmpSetElapsedTime; s_ours.stop = gmpStopGMP;
    s_ours.resume = gmpResumeGMP; s_ours.isStopped = gmpIsGMPStopped; s_ours.setIdle = gmpSetGMPIdle;
    s_ours.clearIdle = gmpClearGMPIdle; s_ours.isIdle = gmpIsGMPIdle; s_ours.setPreProc = gmpSetPreProc;
    s_ours.setPostProc = gmpSetPostProc; s_ours.setErrProc = gmpRegisterErrorProc;
    s_ours.disablePost = gmpDisablePostProc; s_ours.isSysMsg = gmpIsSystemMessage;
    s_ours.setProfile = gmpRegisterProfileCB; s_ours.id2str = gmpID2Str; s_ours.version = gmpVersion;
    s_ours.snap = snapOurs;
    s_ours.reset = gmpResetState;
}

/* ---- run state ---- */

static const API *A;
static GMPADDR *s_base;
static int s_cap;
static GMPGROUP *s_groups[256];
static int s_groupLive[256], s_nGroups;
static int s_nest;
static GMPADDR s_fake;          /* a pointer that is not an address (magic 0) */
static unsigned s_rng;
static int s_trace;     /* GMPTRACE=1: print every step */

static unsigned rnd(void)
{
    s_rng = s_rng * 1103515245u + 12345u;
    return s_rng >> 8;
}

typedef struct { int v[8]; } REC;
static REC *s_log;
static int s_nLog, s_capLog;

static void lg(int t, int a, int b, int c, int d, int e, int f, int g)
{
    REC *r;
    if (s_nLog == s_capLog) {
        s_capLog = s_capLog ? s_capLog * 2 : 4096;
        s_log = (REC *)realloc(s_log, (size_t)s_capLog * sizeof(REC));
    }
    r = &s_log[s_nLog++];
    r->v[0] = t; r->v[1] = a; r->v[2] = b; r->v[3] = c; r->v[4] = d; r->v[5] = e; r->v[6] = f; r->v[7] = g;
}

static int fbits(float f)
{
    int i;
    memcpy(&i, &f, 4);
    return i;
}

static int normAddr(const GMPADDR *a)
{
    if (!a)
        return -1;
    if (a == &s_fake)
        return -2;
    if (a >= s_base && a < s_base + s_cap)
        return (int)(a - s_base);
    return -3;
}

static int groupOrd(const void *g)
{
    int i;
    for (i = s_nGroups - 1; i >= 0; i--)
        if (s_groups[i] == g)
            return i;
    return -1;
}

static void groupSeen(GMPGROUP *g)
{
    if (!g || s_nGroups >= 256)
        return;
    if (groupOrd(g) >= 0 && s_groupLive[groupOrd(g)])
        return;
    s_groups[s_nGroups] = g;
    s_groupLive[s_nGroups++] = 1;
}

static int normUser(const void *u)
{
    int o = u ? groupOrd(u) : -1;
    return o >= 0 ? 0x10000 + o : (int)(INT_PTR)u;
}

static int normProc(const void *p);

/* parameters by message: pointers to structures are logged by content */
static int normParam(int msg, const void *p)
{
    const GMPFOCUS *f = (const GMPFOCUS *)p;
    if (!p)
        return 0;
    switch (msg) {
    case GMP_SET_FOCUS:
        return f->slot * 0x1000000 + (int)f->id * 0x100 + (int)(INT_PTR)f->param;
    case GMP_KILL_FOCUS:
        return f->slot * 0x1000000 + (int)f->id * 0x10000 + f->nmb * 0x100 + (int)(INT_PTR)f->param;
    case GMP_SET_RECT: {
        const float *r = (const float *)p;
        return fbits(r[0]) ^ (fbits(r[1]) * 3) ^ (fbits(r[2]) * 7) ^ (fbits(r[3]) * 13);
    }
    case GMP_SET_COLOR:
    case GMP_SHOW:
        return *(const int *)p;
    }
    if (msg >= 0x300 && msg < 0x310)
        return 0x40000000 + *(const int *)p;
    if (msg == GMP_CREATE || msg == GMP_INIT_DIALOG || msg == GMP_SET_USERDATA)
        return normUser(p);
    return (int)(INT_PTR)p;
}

static int liveAddrs(GMPADDR **out, int dlgToo)
{
    GMPSTATE s;
    int i, n = 0;
    A->snap(&s);
    for (i = 0; i < s.cap; i++)
        if (s.slots[i].id && (dlgToo || s.slots[i].id != GMP_ID_DLG))
            out[n++] = &s.slots[i];
    return n;
}

static GMPADDR *randAddr(int dlgToo)
{
    GMPADDR *l[128];
    int n = liveAddrs(l, dlgToo);
    if (!n || rnd() % 16 == 0)
        return NULL;
    return l[rnd() % (unsigned)n];
}

static int onStack(const GMPGROUP *g)
{
    GMPSTATE s;
    int i;
    A->snap(&s);
    for (i = 0; i < s.nScreens; i++)
        if (s.screens[i] == g)
            return 1;
    return 0;
}

static GMPGROUP *randGroup(void)
{
    int l[256], i, n = 0;
    for (i = 0; i < s_nGroups; i++)
        if (s_groupLive[i])
            l[n++] = i;
    if (!n)
        return NULL;
    return s_groups[l[rnd() % (unsigned)n]];
}

#define N_TIMERS 24

static const unsigned s_ids[] = {GMP_FOURCC('C', 'L', 'S', 'A'), GMP_FOURCC('C', 'L', 'S', 'B'),
                                 GMP_FOURCC('A', 'D', 'R', 'C'), GMP_FOURCC('A', 'D', 'R', 'D')};

static int __cdecl recProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);
static int __cdecl recDlgProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);

static int normProc(const void *p)
{
    if (!p)
        return 0;
    if (p == (const void *)recProc)
        return 1;
    if (p == (const void *)recDlgProc)
        return 2;
    if (p == (const void *)A->grpDefProc)
        return 3;
    return 4;
}

/* nested work from inside a handler */
static void nestedWork(GMPADDR *self)
{
    GMPADDR *a = randAddr(0);
    int v = (int)(rnd() % 1000);
    switch (rnd() % 12) {
    case 0:
        lg(5, 100, A->post(a ? a : self, 0x200 + (int)(rnd() % 8), (void *)(INT_PTR)v, 0, self), 0, 0, 0, 0, 0);
        break;
    case 1:
        lg(5, 101, A->post(a, 0x300, &v, 4, self), 0, 0, 0, 0, 0);
        break;
    case 2:
        if (self)
            lg(5, 102, A->setTimer(self, 0x210, (float)(rnd() % 50) * 0.01f, (void *)(INT_PTR)v, 0, a,
                                   (int)(rnd() % 2)), 0, 0, 0, 0, 0);
        break;
    case 3:
        if (a)
            lg(5, 103, A->killTimer(a, 0x210 + (int)(rnd() % 2)), 0, 0, 0, 0, 0);
        break;
    case 4:
        lg(5, 104, normAddr(A->create(s_ids[rnd() % 4], (int)(rnd() % 6) - 1, rnd() % 2 ? 5 : 1,
                                     rnd() % 2 ? recProc : NULL, (void *)(INT_PTR)(rnd() % 9), -1)), 0, 0, 0, 0, 0);
        break;
    case 5:
        if (a)
            lg(5, 105, A->destroy(a), 0, 0, 0, 0, 0);
        break;
    case 6: {
        unsigned fid = 7;
        int fn = 7;
        lg(5, 106, A->bcastEx(rnd() % 3 ? 0 : s_ids[rnd() % 4], 0x220, (void *)(INT_PTR)v, rnd() & 0xff, self,
                              &fid, &fn), (int)fid, fn, 0, 0, 0);
        break;
    }
    case 7:
        A->disablePost();
        break;
    case 8:
        lg(5, 108, A->setFocus(a, (int)(rnd() % 3), (void *)(INT_PTR)v), 0, 0, 0, 0, 0);
        break;
    case 9:
        if (a)
            lg(5, 109, A->show(a, (int)(rnd() % 2)), 0, 0, 0, 0, 0);
        break;
    case 10:
        if (a)
            lg(5, 110, A->animColor(a, (int)(rnd() % 4), (int)(rnd() % 256), (int)(rnd() % 256),
                                    (float)(rnd() % 30) * 0.01f, rnd() % 2 ? 0x230 : 0, (int)(rnd() % 2)), 0, 0, 0, 0, 0);
        break;
    case 11:
        if (self)
            lg(5, 111, A->setTimer(self, 0x211, 0.0f, NULL, 0, NULL, 1), 0, 0, 0, 0, 0);   /* re-arm from inside */
        break;
    }
}

static int __cdecl recProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int r = 1;
    lg(1, msg, normAddr(from), normParam(msg, param), normUser(user), normAddr(self), self ? (int)self->id : 0,
       self ? self->nmb : 0);
    switch (msg) {
    case GMP_CREATE:
    case GMP_SET_FOCUS:
    case GMP_SET_USERDATA:
        r = rnd() % 7 != 0;
        break;
    case GMP_SET_COLOR:
        if (rnd() % 4 == 0)
            *(unsigned *)param ^= 0x01000000u;
        break;
    default:
        r = rnd() % 6 != 0;
        break;
    }
    if (s_nest < 2 && msg != GMP_DESTROY && rnd() % 3 == 0) {
        s_nest++;
        nestedWork(self);
        s_nest--;
    }
    return r;
}

static int __cdecl recDlgProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int r;
    if (self && self->id == GMP_ID_DLG && user && (msg == GMP_CREATE || msg == GMP_INIT_DIALOG))
        groupSeen((GMPGROUP *)user);
    lg(1, 0x1000 + msg, normAddr(from), normParam(msg, param), normUser(user), normAddr(self), 0, 0);
    if ((msg == GMP_TERM_DIALOG || msg == GMP_DESTROY) && user) {     /* the group is being freed */
        int o = groupOrd(user);
        if (o >= 0)
            s_groupLive[o] = 0;
    }
    if (msg == GMP_SCREEN_CLOSE && rnd() % 3 == 0)
        return 0;
    r = A->grpDefProc(msg, from, param, user, self);
    lg(1, 0x2000 + msg, r, 0, 0, 0, 0, 0);
    return r;
}

static void __cdecl recProfile(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self, unsigned id,
                               int result)
{
    lg(2, msg, normAddr(from), (int)id & 0x80000000 ? 0 : normParam(msg, param), normUser(user), normAddr(self),
       (int)id, result);
}

static int __cdecl recPost(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self, unsigned id, int result)
{
    (void)param;
    lg(3, msg, normAddr(from), normUser(user), normAddr(self), (int)id, result, 0);
    if (msg >= 0x200 && rnd() % 5 == 0)
        return !result;
    return result;
}

static int __cdecl recErr(int code, GMPADDR *from, void *param, GMPERRINFO *info, GMPADDR *addr)
{
    int p;
    if (param && groupOrd(param) >= 0)
        p = 0x10000 + groupOrd(param);              /* gmpGroupAdd */
    else if (param && info->msg == 0)
        p = ((GMPFOCUS *)param)->slot;              /* gmpSetFocus */
    else
        p = normParam(info->msg, param);
    lg(4, code, normAddr(from), p, (int)info->id, info->nmb * 0x10000 + info->msg, normAddr(info->addr),
       normAddr(addr));
    return 0;
}

static int __cdecl recPre(int msg, void *a, void *b, void *c, void *d, void *e)
{
    lg(7, msg, (int)(INT_PTR)a, (int)(INT_PTR)b, (int)(INT_PTR)c, (int)(INT_PTR)d, (int)(INT_PTR)e, 0);
    return msg & 1;
}

/* ---- state hash ---- */

static unsigned s_h;
static void hi(int v)
{
    unsigned char b[4];
    int i;
    memcpy(b, &v, 4);
    for (i = 0; i < 4; i++)
        s_h = (s_h ^ b[i]) * 16777619u;
}

static void hashMsg(const GMPSTATE *s, const GMPMSG *e)
{
    hi((int)e->fromId); hi(e->fromNmb); hi(normAddr(e->from));
    hi((int)e->toId); hi(e->toNmb); hi(normAddr(e->to));
    hi(e->msg); hi((int)e->flags); hi(fbits(e->time));
    if (s->data && (unsigned char *)e->param >= s->data &&
        (unsigned char *)e->param < s->data + s->dataSize * (s->queueSize + s->nTimers))
        hi(0x40000000 + *(int *)e->param);
    else
        hi((int)(INT_PTR)e->param);
}

static unsigned stateHash(void)
{
    GMPSTATE s;
    int i, k;
    A->snap(&s);
    s_h = 2166136261u;
    hi((int)s.cacheId); hi(s.cacheNmb); hi(normAddr(s.cacheAddr)); hi(s.freeHint); hi(s.hi);
    for (i = 0; i < 16; i++)
        hi(normAddr(s.focus[i]));
    hi(s.nScreens);
    for (i = 0; i < s.nScreens; i++)
        hi(groupOrd(s.screens[i]));
    hi(s.timerFree); hi(s.queueHead); hi(s.timerHi); hi(s.queueTail); hi(s.depth); hi(fbits(s.fpsTime));
    hi(s.idle); hi(s.nTimers); hi(fbits(s.time)); hi((int)s.frames); hi(s.classCap); hi(s.stopped);
    hi(fbits(s.dt)); hi((int)s.state); hi(s.nClasses); hi(s.count); hi(s.queueSize); hi(s.cap); hi(s.dataSize);
    hi(fbits(s.fps));
    if (!(s.state & 1))
        return s_h;
    for (i = 0; i < s.cap; i++) {
        GMPADDR *a = &s.slots[i];
        hi((int)a->magic); hi((int)a->id); hi(a->nmb); hi((int)a->flags); hi((int)a->anim); hi(a->prio);
        if (a->id) {    /* free slots keep stale pointers (user data and group of a freed dialog) */
            hi(normProc((void *)a->proc)); hi(normUser(a->user)); hi(groupOrd(a->group));
        }
        for (k = 0; k < 4; k++)
            hi(fbits(a->rect[k]));
        hi((int)a->color); hi(a->index); hi(a->cls ? (int)(a->cls - s.classes) : -1);
        hi(normAddr(s.sorted[i]));
        for (k = 0; k < (int)sizeof(GMPANIM) / 4; k++)
            hi(((int *)&s.anims[i])[k]);
    }
    for (i = 0; i <= s.cap / 8; i++)
        hi(s.nmbUsed[i]);
    for (i = 0; i < s.queueSize; i++)
        hashMsg(&s, &s.queue[i]);
    for (i = 0; i < s.nTimers; i++)
        hashMsg(&s, &s.timers[i]);
    for (i = 0; i < s.nClasses; i++) {
        hi((int)s.classes[i].id); hi(normProc((void *)s.classes[i].proc)); hi(s.classes[i].prio);
        for (k = 0; k < 8; k++)
            hi(((int *)s.classes[i].name)[k]);
    }
    for (i = 0; i < s_nGroups; i++) {
        GMPGROUP *g = s_groups[i];
        if (!s_groupLive[i])
            continue;
        hi((int)g->magic); hi(g->cap); hi(g->count);
        for (k = 0; k < g->count; k++)
            hi(normAddr(g->items[k]));
        hi(normAddr(g->focus)); hi(normUser(g->user)); hi(normAddr(g->addr)); hi((int)g->flags);
        hi(fbits(g->timer)); hi(g->timerMsg); hi((int)(INT_PTR)g->timerParam); hi(g->timerBusy); hi(g->busy);
    }
    return s_h;
}

/* ---- scenario ---- */

static void step(int op)
{
    GMPADDR *a = randAddr(rnd() % 4 == 0), *b = randAddr(1);
    GMPGROUP *g = randGroup();
    int v = (int)(rnd() % 1000), r;
    unsigned id = s_ids[rnd() % 4];
    switch (op) {
    case 0: {
        int nmb = rnd() % 4 == 0 ? -1 : (int)(rnd() % 6), prio = rnd() % 3 == 0 ? -1 : (int)(rnd() % 9) - 4;
        unsigned fl = rnd() & 0x7;
        fl |= (rnd() % 4 == 0 ? GMPA_DISABLED : 0) | (rnd() % 2 ? GMPA_SELECTABLE : 0);
        if (rnd() % 2)
            r = normAddr(A->createParam(id, nmb, fl, rnd() % 3 ? recProc : NULL, (void *)(INT_PTR)(rnd() % 9),
                                        (void *)(INT_PTR)v, prio));
        else
            r = normAddr(A->create(id, nmb, fl, rnd() % 3 ? recProc : NULL, (void *)(INT_PTR)(rnd() % 9), prio));
        lg(5, op, r, 0, 0, 0, 0, 0);
        break;
    }
    case 1:
        if (a && a->id != GMP_ID_DLG)
            lg(5, op, A->destroy(a), 0, 0, 0, 0, 0);
        else
            A->destroyId(id, (int)(rnd() % 8));
        break;
    case 2: {
        unsigned nid = 0;
        int nn = 0;
        GMPADDR *it = NULL;
        lg(5, op, normAddr(A->find(id, (int)(rnd() % 6))), A->getFreeNmb(id), 0, 0, 0, 0);
        while ((it = A->getNext(it, &nid, &nn)) != NULL)
            lg(5, op, normAddr(it), (int)nid, nn, 0, 0, 0);
        break;
    }
    case 3:
        if (rnd() % 8 == 0)
            lg(5, op, A->send(rnd() % 2 ? NULL : &s_fake, 0x240, (void *)(INT_PTR)v, b), 0, 0, 0, 0, 0);
        else if (rnd() % 4 == 0)
            lg(5, op, A->sendId(id, (int)(rnd() % 6), 0x241, (void *)(INT_PTR)v, b), 0, 0, 0, 0, 0);
        else if (a)
            lg(5, op, rnd() % 2 ? A->send(a, 0x242, (void *)(INT_PTR)v, b) : A->send(a, 0x300, &v, b), 0, 0, 0, 0, 0);
        break;
    case 4: {
        unsigned fid = 9, fl = rnd() & 0xff;
        int fn = 9, msg = rnd() % 5 == 0 ? GMP_TIMER : 0x250 + (int)(rnd() % 4);
        if (rnd() % 4 == 0)
            fl |= GMPB_SORTED;
        r = A->bcastEx(rnd() % 4 ? 0 : id, msg, (void *)(INT_PTR)v, fl, b, rnd() % 2 ? &fid : NULL,
                       rnd() % 2 ? &fn : NULL);
        lg(5, op, r, (int)fid, fn, (int)fl, 0, 0);
        if (rnd() % 3 == 0)
            lg(5, op, A->bcastMsg(0x251, (void *)(INT_PTR)v, GMPB_SORTED | (rnd() & 0x8f)), 0, 0, 0, 0, 0);
        if (rnd() % 3 == 0)
            lg(5, op, A->bcastId(id, 0x252, (void *)(INT_PTR)v, rnd() & 0xff), 0, 0, 0, 0, 0);
        break;
    }
    case 5:
        if (rnd() % 2)
            lg(5, op, A->post(a, 0x260 + (int)(rnd() % 3), (void *)(INT_PTR)v, 0, b), 0, 0, 0, 0, 0);
        else
            lg(5, op, A->post(a, 0x300, &v, rnd() % 6 ? 4 : 40, b), 0, 0, 0, 0, 0);
        break;
    case 6:
        if (rnd() % 3)
            lg(5, op, A->setTimer(a, 0x270 + (int)(rnd() % 3), (float)(rnd() % 40) * 0.01f - 0.02f,
                                  (void *)(INT_PTR)v, 0, b, (int)(rnd() % 2)), 0, 0, 0, 0, 0);
        else
            lg(5, op, A->killTimer(a, 0x270 + (int)(rnd() % 3)), 0, 0, 0, 0, 0);
        break;
    case 7: {
        static const unsigned ms[] = {0, 16, 33, 100, 250, 0xffffffffu, 0xfffffffeu, 7};
        A->callFrame(ms[rnd() % 8], rnd() % 2 ? 0.0f : 0.0001f, rnd() % 2 ? 0.2f : 0.05f);
        if (rnd() % 8 == 0)
            A->setElapsed((unsigned)(rnd() % 300), 0.0001f, 0.2f);
        break;
    }
    case 8:
        r = A->setFocus(rnd() % 10 == 0 ? &s_fake : a, (int)(rnd() % 18) - 1, (void *)(INT_PTR)v);
        lg(5, op, r, normAddr(A->getFocus((int)(rnd() % 18) - 1)), 0, 0, 0, 0);
        break;
    case 9: {
        float rc[4], out[4] = {0};
        if (!a)
            break;
        switch (rnd() % 7) {
        case 0: lg(5, op, A->show(a, (int)(rnd() % 3)), 0, 0, 0, 0, 0); break;
        case 1:
            rc[0] = (float)(rnd() % 100); rc[1] = (float)(rnd() % 100);
            rc[2] = rc[0] + (float)(rnd() % 50); rc[3] = rc[1] + (float)(rnd() % 50);
            lg(5, op, A->setRect(a, rc), A->getRect(a, out), fbits(out[2]), 0, 0, 0);
            break;
        case 2: lg(5, op, A->setColor(a, rnd()), (int)A->getColor(a), 0, 0, 0, 0); break;
        case 3:     /* the user data of a dialog address is its group */
            if (a->id != GMP_ID_DLG)
                lg(5, op, A->setUserData(a, (void *)(INT_PTR)(rnd() % 9)), 0, 0, 0, 0, 0);
            break;
        case 4:
            lg(5, op, A->animColor(a, (int)(rnd() % 5), (int)(rnd() % 256), (int)(rnd() % 256),
                                   (float)(rnd() % 50) * 0.013f, rnd() % 2 ? 0x280 : 0, (int)(rnd() % 2)), 0, 0, 0, 0, 0);
            break;
        case 5: lg(5, op, A->stopColorAnim(a), A->stopRectAnim(a), 0, 0, 0, 0); break;
        case 6: {   /* a rectangle animation: nothing in the game starts one, so set it up directly */
            GMPSTATE s;
            GMPANIM *an;
            int k;
            A->snap(&s);
            an = &s.anims[a->index];
            for (k = 0; k < 4; k++) {
                an->from[k] = (float)(rnd() % 200) * 0.37f;
                an->to[k] = (float)(rnd() % 200) * 0.53f;
            }
            an->time = 0.0f;
            an->length = (float)(rnd() % 40) * 0.021f;
            an->endMsg = rnd() % 2 ? 0x281 : 0;
            an->always = (int)(rnd() % 2);
            a->anim |= 4;
            break;
        }
        }
        lg(5, op, A->isVisible(a), groupOrd(A->getGroup(a)), 0, 0, 0, 0);
        break;
    }
    case 10:
        switch (rnd() % 6) {
        case 0: A->setIdle(); break;
        case 1: A->clearIdle(); break;
        case 2: A->stop(); break;
        case 3: A->resume(); break;
        case 4: lg(5, op, A->isSysMsg((int)(rnd() % 4), (void *)1, (void *)2, (void *)3, (void *)4, (void *)5), 0, 0, 0, 0, 0); break;
        case 5: lg(5, op, A->isIdle(), A->isStopped(), A->version(), 0, 0, 0); break;
        }
        break;
    case 11: {      /* groups */
        float pt[2];
        switch (rnd() % 12) {
        case 0: {
            GMPGROUP *ng = A->grpCreate((int)(rnd() % 4), rnd() % 2 ? GMPA_VISIBLE : 0, rnd() % 2 ? recDlgProc : NULL,
                                        (void *)(INT_PTR)v, (void *)(INT_PTR)(rnd() % 5), (int)(rnd() % 5));
            groupSeen(ng);
            lg(5, op, groupOrd(ng), 0, 0, 0, 0, 0);
            break;
        }
        case 1:
            if (g && !onStack(g) && rnd() % 3 == 0) {
                int o = groupOrd(g);
                lg(5, op, A->grpDestroy(g, (int)(rnd() % 2)), o, 0, 0, 0, 0);
                s_groupLive[o] = 0;
            }
            break;
        case 2:     /* a dialog's own address stays out of other groups (its group would outlive it) */
            lg(5, op, A->grpAdd(g, rnd() % 6 ? (a && a->id == GMP_ID_DLG ? NULL : a) : &s_fake), 0, 0, 0, 0, 0);
            break;
        case 3:
            lg(5, op, normAddr(A->grpCreateMember(g, s_ids[rnd() % 2], rnd() % 2 ? -1 : (int)(rnd() % 5),
                                                  GMPA_SELECTABLE | (rnd() % 4 == 0 ? GMPA_DISABLED : 0))), 0, 0, 0, 0, 0);
            break;
        case 4:
            lg(5, op, normAddr(A->grpFind(g, rnd() % 2 ? 0 : id, rnd() % 3 ? -1 : (int)(rnd() % 1005))), 0, 0, 0, 0, 0);
            break;
        case 5:
            if (rnd() % 2)
                lg(5, op, A->grpSetFocus(g, a), 0, 0, 0, 0, 0);
            else
                lg(5, op, A->grpSetFocusId(g, rnd() % 2 ? 0 : id, -1), 0, 0, 0, 0, 0);
            if (g) {
                unsigned fid = 0;
                int fn = 0;
                GMPADDR *f = A->grpGetFocus(g, &fid, &fn);
                lg(5, op, normAddr(f), (int)fid, fn, normAddr(A->grpNext(g, f)), normAddr(A->grpPrev(g, f)),
                   normAddr(A->grpPrev(g, NULL)));
            }
            break;
        case 6: lg(5, op, A->grpSetSelectable(g, a, (int)(rnd() % 2)), 0, 0, 0, 0, 0); break;
        case 7:
            lg(5, op, A->grpBcast(g, 0x290, (void *)(INT_PTR)v, rnd() % 4, b), A->grpSend(g, 0x291, NULL, b), 0, 0, 0, 0);
            break;
        case 8:
            pt[0] = (float)(rnd() % 160) - 10.0f;
            pt[1] = (float)(rnd() % 160) - 10.0f;
            lg(5, op, normAddr(A->grpHitTest(rnd() % 4 ? g : NULL, pt, (int)(rnd() % 2))), 0, 0, 0, 0, 0);
            break;
        case 9:
            if (rnd() % 2)
                lg(5, op, A->grpBusy(g), A->grpIsBusy(g), 0, 0, 0, 0);
            else
                lg(5, op, A->grpUnbusy(g), A->grpIsBusy(g), 0, 0, 0, 0);
            break;
        case 10:    /* the dialog timer (set by game code directly in the structure) */
            if (g) {
                g->timer = (float)(rnd() % 30) * 0.01f;
                g->timerMsg = 0x2a0 + (int)(rnd() % 2);
                g->timerParam = (void *)(INT_PTR)v;
                g->timerBusy = (int)(rnd() % 2);
                if (g->timerBusy)
                    A->grpBusy(g);
            }
            break;
        case 11:
            if (g && g->addr)
                lg(5, op, A->send(g->addr, rnd() % 2 ? GMP_RENDER : GMP_SET_FOCUS, NULL, NULL), 0, 0, 0, 0, 0);
            break;
        }
        break;
    }
    case 12: {      /* screens */
        GMPGROUP *t;
        switch (rnd() % 5) {
        case 0:
        case 1:
            t = A->pushScreen(rnd() % 2 ? recDlgProc : NULL, (void *)(INT_PTR)v, rnd() & 0xf);
            groupSeen(t);
            lg(5, op, groupOrd(t), groupOrd(A->topScreen()), 0, 0, 0, 0);
            break;
        case 2: {
            GMPGROUP *p = rnd() % 3 ? NULL : (rnd() % 2 ? A->topScreen() : g);
            int pop = rnd() % 6 != 0, o;
            if (!pop && p && onStack(p))    /* would leave a freed group on the stack */
                p = NULL;
            o = groupOrd(p);
            lg(5, op, A->popScreen(p, (int)(rnd() % 2), pop, (int)(rnd() % 2)), o, 0, 0, 0, 0);
            break;
        }
        case 3:
            A->closeScreens((int)(rnd() % 2));
            lg(5, op, groupOrd(A->topScreen()), 0, 0, 0, 0, 0);
            break;
        case 4:
            if ((t = A->topScreen()) != NULL)
                lg(5, op, A->grpSend(t, GMP_SCREEN_CLOSE, NULL, NULL), 0, 0, 0, 0, 0);
            break;
        }
        break;
    }
    case 13: {      /* classes */
        static const char *names[] = {"Alpha", "alpha", "Beta", "Alpha Two", "Gamma", ""};
        char s[8];
        GMPCLASS *c = A->findClassName(names[rnd() % 6], rnd() % 8);
        lg(5, op, c ? (int)c->id : 0, A->findClassID(id) != NULL, 0, 0, 0, 0);
        A->id2str(id, s);
        lg(5, op, *(int *)s, s[4], 0, 0, 0, 0);
        if (rnd() % 4 == 0)
            lg(5, op, A->registerClass(GMP_FOURCC('C', 'L', 'S', 'E'), names[rnd() % 6], recProc, 2), 0, 0, 0, 0, 0);
        break;
    }
    }
}

static int crashFilter(EXCEPTION_POINTERS *ep)
{
    printf("    exception %08lx at %p (access %p)\n", ep->ExceptionRecord->ExceptionCode,
           ep->ExceptionRecord->ExceptionAddress,
           ep->ExceptionRecord->NumberParameters > 1 ? (void *)ep->ExceptionRecord->ExceptionInformation[1] : NULL);
    return EXCEPTION_EXECUTE_HANDLER;
}

static void runScenarioRaw(const API *api, unsigned seed, int nOps);

/* one scenario on one implementation, logged into s_log; a crash ends the log with a type 9 record */
static void runScenario(const API *api, unsigned seed, int nOps)
{
    __try {
        runScenarioRaw(api, seed, nOps);
    } __except (crashFilter(GetExceptionInformation())) {
        lg(9, 0, 0, 0, 0, 0, 0, 0);
    }
}

static void runScenarioRaw(const API *api, unsigned seed, int nOps)
{
    GMPSTATE s;
    int i, r[5];
    A = api;
    s_rng = seed;
    s_nLog = 0;
    s_nGroups = 0;
    s_nest = 0;
    memset(&s_fake, 0, sizeof(s_fake));
    A->reset();
    r[0] = A->init(48, 12, N_TIMERS, 16);
    r[1] = A->init(10, 0, 0, 0);
    lg(5, -1, r[0], r[1], 0, 0, 0, 0);
    if (api == &s_orig) {   /* the original trims the timer count by reading one entry past the end: give it a
                             * zero entry there, as the rebuild has */
        GMPMSG *t = (GMPMSG *)HeapAlloc(GetProcessHeap(), HEAP_ZERO_MEMORY, (N_TIMERS + 1) * sizeof(GMPMSG));
        GMPMSG *old = ORIG(GMPMSG *, 0x710efc);
        for (i = 0; i < N_TIMERS; i++)
            t[i].buf = old[i].buf;
        ORIG_FN(void (__cdecl *)(void *), 0x402ad0)(old);
        ORIG(GMPMSG *, 0x710efc) = t;
    }
    A->snap(&s);
    s_base = s.slots;
    s_cap = s.cap;
    r[0] = A->initClasses(6);
    r[1] = A->initClasses(6);
    lg(5, -2, r[0], r[1], 0, 0, 0, 0);
    r[0] = A->registerClass(s_ids[0], "Alpha", recProc, 5);
    r[1] = A->registerClass(s_ids[1], "Beta", recProc, -3);
    r[2] = A->registerClass(GMP_ID_DLG, "Dialog", recDlgProc, 0);
    r[3] = A->registerClass(s_ids[2], "ALPHA", recProc, 1);
    r[4] = A->registerClass(s_ids[3], NULL, recProc, 1);
    lg(5, -3, r[0], r[1], r[2], r[3], r[4], 0);
    A->setProfile(rnd() % 4 ? recProfile : NULL);
    r[0] = A->setPostProc(rnd() % 3 ? recPost : NULL) != NULL;
    r[1] = A->setErrProc(recErr) != NULL;
    r[2] = A->setPreProc(recPre) != NULL;
    lg(5, -4, r[0], r[1], r[2], 0, 0, 0);
    for (i = 0; i < nOps; i++) {
        int op = (int)(rnd() % 14);
        if (s_trace)
            printf("    %s op %d: %d\n", api->name, i, op);
        lg(6, i, op, 0, 0, 0, 0, 0);
        step(op);
        if (rnd() % 3 == 0)
            A->callFrame(16, 0.0001f, 0.2f);
        lg(6, i, (int)stateHash(), 0, 0, 0, 0, 0);
    }
    r[0] = A->term();
    r[1] = A->term();
    lg(5, -5, r[0], r[1], 0, 0, 0, 0);
}

static long s_cov[20];

/* what the last log exercised (type 1 = handler calls, 4 = errors, 9 = crash) */
static void coverage(void)
{
    int i;
    for (i = 0; i < s_nLog; i++) {
        const int *v = s_log[i].v;
        int m = v[1];
        if (v[0] == 9)
            s_cov[19]++;
        if (v[0] == 4)
            s_cov[m == 1 ? 14 : m == 2 ? 15 : m == 15 ? 16 : m == 16 ? 17 : 18]++;
        if (v[0] != 1 || m >= 0x2000)
            continue;
        m &= 0xfff;
        if ((m >= 0x270 && m <= 0x272) || m == 0x210 || m == 0x211)
            s_cov[0]++;
        if (m == 0x211)
            s_cov[1]++;
        if ((m >= 0x260 && m <= 0x262) || (m >= 0x200 && m <= 0x207) || m == 0x300)
            s_cov[2]++;
        if (m == 0x300)
            s_cov[3]++;
        if (m == 0x230 || m == 0x280)
            s_cov[4]++;
        if (m == 0x281)
            s_cov[5]++;
        if (m == 0x2a0 || m == 0x2a1)
            s_cov[6]++;
        if (m == GMP_SCREEN_TOP)
            s_cov[7]++;
        if (m == GMP_SCREEN_CLOSE)
            s_cov[8]++;
        if (m == GMP_GOT_GROUP_FOCUS)
            s_cov[9]++;
        if (m == GMP_LOST_GROUP_FOCUS)
            s_cov[10]++;
        if (m == GMP_SET_FOCUS)
            s_cov[11]++;
        if (m == GMP_KILL_FOCUS)
            s_cov[12]++;
        if (v[5] == -1)
            s_cov[13]++;
    }
}

static void printRec(const char *who, const REC *r)
{
    printf("    %-8s type %d: %d %d %d %d %d %d %d\n", who, r->v[0], r->v[1], r->v[2], r->v[3], r->v[4], r->v[5],
           r->v[6], r->v[7]);
}

int test_gmp(int iters)
{
    int seeds = iters / 500 + 8, nOps = 300, k, fails = 0;
    long calls = 0;
    apiInit();
    s_trace = getenv("GMPTRACE") != NULL;
    for (k = 0; k < seeds; k++) {
        unsigned seed = 0x9e3779b9u * (unsigned)(k + 1);
        REC *orig;
        int nOrig, i;
        runScenario(&s_orig, seed, nOps);
        nOrig = s_nLog;
        orig = (REC *)malloc((size_t)nOrig * sizeof(REC));
        memcpy(orig, s_log, (size_t)nOrig * sizeof(REC));
        runScenario(&s_ours, seed, nOps);
        calls += nOrig;
        coverage();
        for (i = 0; i < nOrig && i < s_nLog; i++)
            if (memcmp(&orig[i], &s_log[i], sizeof(REC)))
                break;
        if (i < nOrig || i < s_nLog) {
            int j;
            fails++;
            printf("  gmp scenario %d: logs differ at record %d (original %d records, rebuild %d)\n", k, i, nOrig,
                   s_nLog);
            for (j = i > 6 ? i - 6 : 0; j < i + 2; j++) {
                if (j < nOrig)
                    printRec(j == i ? "orig >" : "orig", &orig[j]);
                if (j < s_nLog)
                    printRec(j == i ? "ours >" : "ours", &s_log[j]);
            }
        }
        free(orig);
        if (fails >= 3)
            break;
    }
    printf("  %-28s %ld logged calls in %d scenarios: %s\n", "gmp behaviour", calls, k < seeds ? k + 1 : seeds,
           fails ? "MISMATCH" : "identical");
    printf("    covered: timers fired %ld (re-armed inside %ld), posted %ld (with data %ld), colour / rect anim ends"
           " %ld / %ld,\n    dialog timers %ld, screen tops %ld, closes %ld, group focus got / lost %ld / %ld,"
           " set / kill focus %ld / %ld,\n    class calls %ld, errors 1/2/15/16/100: %ld/%ld/%ld/%ld/%ld,"
           " crashes %ld\n",
           s_cov[0], s_cov[1], s_cov[2], s_cov[3], s_cov[4], s_cov[5], s_cov[6], s_cov[7], s_cov[8], s_cov[9],
           s_cov[10], s_cov[11], s_cov[12], s_cov[13], s_cov[14], s_cov[15], s_cov[16], s_cov[17], s_cov[18],
           s_cov[19]);
    return fails ? 1 : 0;
}
