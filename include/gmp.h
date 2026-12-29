/* gmp: the engine's message system (RCCARS.exe 0x43e2c0 - 0x4412e0).
 *
 * Every part of the game is an "address": a slot with a FourCC id, a number and a handler procedure. The game
 * talks to them with messages: sent directly, broadcast to every address (optionally in priority order, to the
 * registered classes too), posted to a queue for the next frame, or delivered by timers. gmpCallFrame() runs once
 * per frame: posted messages, timers and the rectangle / colour animations of the addresses.
 * On top of addresses: classes (default procedure and priority per FourCC), 16 focus slots (slot 0 = keyboard
 * focus of the interface), groups ('&DLG' dialogs with member addresses, a focused member and a timer) and the
 * screen stack of dialogs.
 *
 * Structures keep the original field order; their 32-bit offsets are noted and checked in the x86 build only
 * (pointers make them larger in the 64-bit build). Names in the original export table: gmpCreateAddress,
 * gmpCreateAddressParam, gmpDestroyAddress, _gmpDestroyAddress (here gmpDestroyAddressPtr), gmpGetFreeNmb,
 * gmpFindAddress, gmpGetNextAddress, _gmpSetElapsedTime, gmpCallFrame, gmpInit, gmpVersion, gmpID2Str, gmpTerm,
 * gmpRegisterProfileCB, gmpInitClasses, gmpRegisterClass, gmpFindClassName, gmpFindClassID, gmpStopGMP,
 * gmpResumeGMP, gmpIsGMPStopped, gmpSetGMPIdle, gmpClearGMPIdle, gmpIsGMPIdle, gmpSetPreProc, gmpSetPostProc,
 * gmpRegisterErrorProc, gmpDisablePostProc, gmpIsSystemMessage. The other names are ours. */
#ifndef GMP_H
#define GMP_H

#define GMP_MAGIC 0x474d5053u       /* 'GMPS' in every address slot and group */
#define GMP_FOURCC(a, b, c, d) (((unsigned)(a) << 24) | ((unsigned)(b) << 16) | ((unsigned)(c) << 8) | (unsigned)(d))
#define GMP_ID_DLG GMP_FOURCC('&', 'D', 'L', 'G')   /* group (dialog) address */
#define GMP_ID_STA GMP_FOURCC('&', 'S', 'T', 'A')   /* startup sequencer */
#define GMP_ID_DLL GMP_FOURCC('&', 'D', 'L', 'L')   /* CRSGame20.dll system address */
#define GMP_ID_CMD GMP_FOURCC('&', 'C', 'M', 'D')   /* script / console command handlers */

/* messages; the named ones are the script constants registered by game event 7 (0x4a34d0) */
enum {
    GMP_CREATE = 1,             /* param = create parameter of gmpCreateAddressParam */
    GMP_DESTROY = 2,
    GMP_TIMER = 3,              /* every frame (gmFrameTick, priority order) */
    GMP_SET_USERDATA = 4,       /* param = new user data; returning 0 refuses it */
    GMP_SYSTEM_STOP = 5,        /* broadcast by gmpStopGMP */
    GMP_SYSTEM_RESUME = 6,      /* broadcast by gmpResumeGMP */
    GMP_SUSPENDED = 7,
    GMP_RESUMED = 8,
    GMP_SET_FOCUS = 9,          /* param = GMPFOCUS*; returning 0 refuses the focus */
    GMP_KILL_FOCUS = 10,        /* param = GMPFOCUS* (the new owner) */
    GMP_SET_RECT = 0xb,         /* param = float[4] new rectangle, before it is stored */
    GMP_SET_COLOR = 0xc,        /* param = unsigned* ARGB colour; the handler may change it before it is stored */
    GMP_SHOW = 0xd,             /* param = int* visible */
    GMP_INIT_DIALOG = 0xe,      /* to a new group's address, param = create parameter */
    GMP_TERM_DIALOG = 0xf,
    GMP_COMMAND = 0x10,         /* a script or console line to the '&CMD' addresses */
    GMP_GOT_GROUP_FOCUS = 0x11, /* from = the group's address */
    GMP_LOST_GROUP_FOCUS = 0x12,
    GMP_SELECTABLE = 0x13,
    GMP_SCREEN_TOP = 0x14,      /* a screen became the top of the stack */
    GMP_RENDER = 0x15,          /* every frame to the visible addresses (gmFrameTick: priority order); a visible
                                 * dialog passes it to its visible members as 0x16; '&STA' draws the loading screen */
    GMP_RENDER_ITEM = 0x16,
    GMP_SCREEN_CLOSE = 0x17,    /* the default dialog procedure pops the screen */
    GMP_TIMER_CLASS = 100,      /* every frame to the class procedures and the GMPA_CLASS_TICK addresses */
    GMP_INIT_APP = 0x69,
    GMP_TERM_APP = 0x6a,
    GMP_INIT_MAP = 0x6b,
    GMP_TERM_MAP = 0x6c,
    GMP_INIT = 0x6d,
    GMP_TERM = 0x6e,
    GMP_KEY_PRESSED = 0x70,
    GMP_NOTIFY = 0x7c
};

/* (modern, not in the original) the mouse wheel over the menus (gmsi.c, from WM_MOUSEWHEEL): to the top screen's
 * address, param = int* the notches, + away from the user (up) */
#define GMP_WHEEL 0x2f0

/* address flags (GMPADDR.flags) */
#define GMPA_CLASS_TICK  0x0001     /* reached by broadcasts with GMPB_FLAGGED (GMP_TIMER_CLASS every frame) */
#define GMPA_VISIBLE     0x0004
#define GMPA_NET         0x0008     /* network object: the game's pre/post procedures act on it */
#define GMPA_DISABLED    0x1000
#define GMPA_SELECTABLE  0x2000     /* can take the group focus */
#define GMPA_FOCUSED     0x4000     /* has the group focus */

/* broadcast flags (gmpBroadcastEx) */
#define GMPB_FLAGGED     0x01       /* only addresses with GMPA_CLASS_TICK */
#define GMPB_NO_ADDR     0x02       /* skip the addresses (used for the class pass) */
#define GMPB_STOP        0x04       /* stop at the first handler that returns 0 */
#define GMPB_CLASSES     0x08       /* also the class procedures, after the addresses ... */
#define GMPB_CLASSES_FIRST 0x10     /* ... or before them */
#define GMPB_SORTED      0x20       /* addresses in priority order (then slot order) */
#define GMPB_NOT_SENDER  0x40       /* skip the sender */
#define GMPB_VISIBLE     0x80       /* only visible addresses */

/* screen flags (gmpPushScreen) */
#define GMPS_KEEP        0x01       /* gmpCloseScreens(0) stops at this screen */
#define GMPS_HIDE_BELOW  0x02       /* hides the screens below while it is on top */
#define GMPS_IDLE        0x04       /* gmp is idle (timers and animations wait) while it is on the stack */
#define GMPS_NO_STACK    0x08       /* only create the dialog group, do not push it */

/* error codes of the error procedure */
#define GMPE_NOT_FOUND   1          /* gmpDestroyAddress: no such address */
#define GMPE_NO_TARGET   2          /* send: no such address */
#define GMPE_FOCUS       0xf        /* gmpSetFocus: invalid address */
#define GMPE_GROUP_ADD   0x10       /* gmpGroupAdd: invalid address */
#define GMPE_BAD_ADDRESS 100        /* not a valid address pointer */

typedef struct GMPADDR GMPADDR;
typedef struct GMPGROUP GMPGROUP;

/* handler: msg, sender (may be NULL), parameter, the address's user data, the address itself */
typedef int (*GMPPROC)(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);
/* called before (id plain, result 0) and after (id | 0x80000000, with the result) every handler call, and with
 * all zeros at the start of gmpCallFrame */
typedef void (*GMPPROFILEPROC)(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self, unsigned id,
                               int result);
/* after every handler call unless the handler called gmpDisablePostProc(); returns the result to use */
typedef int (*GMPPOSTPROC)(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self, unsigned id,
                           int result);
/* gmpIsSystemMessage passes its six arguments through */
typedef int (*GMPPREPROC)(int msg, void *a, void *b, void *c, void *d, void *e);

typedef struct GMPERRINFO {
    unsigned id;                /* +0x00 */
    int nmb;                    /* +0x04 */
    int msg;                    /* +0x08 */
    GMPADDR *addr;              /* +0x0c */
} GMPERRINFO;
typedef int (*GMPERRPROC)(int code, GMPADDR *from, void *param, GMPERRINFO *info, GMPADDR *addr);

struct GMPADDR {                /* 0x40 bytes in the 32-bit original */
    unsigned magic;             /* +0x00 GMP_MAGIC */
    unsigned id;                /* +0x04 FourCC, 0 = free slot */
    int nmb;                    /* +0x08 */
    unsigned flags;             /* +0x0c GMPA_* */
    unsigned anim;              /* +0x10 running animations: 4 rectangle, 8 << n colour byte n */
    int prio;                   /* +0x14 broadcast order of GMPB_SORTED */
    GMPPROC proc;               /* +0x18 */
    void *user;                 /* +0x1c */
    float rect[4];              /* +0x20 left, top, right, bottom */
    unsigned color;             /* +0x30 ARGB */
    GMPGROUP *group;            /* +0x34 */
    int index;                  /* +0x38 slot number */
    struct GMPCLASS *cls;       /* +0x3c */
};

typedef struct GMPCLASS {       /* 0x2c bytes */
    char name[0x20];            /* +0x00 */
    unsigned id;                /* +0x20 */
    GMPPROC proc;               /* +0x24 default procedure */
    int prio;                   /* +0x28 default priority */
} GMPCLASS;

typedef struct GMPFOCUS {       /* parameter of GMP_SET_FOCUS / GMP_KILL_FOCUS */
    int slot;
    unsigned id;                /* KILL_FOCUS: the new owner; SET_FOCUS: the old owner's number (sic) */
    int nmb;                    /* KILL_FOCUS: the new owner; SET_FOCUS: left uninitialised by the original */
    void *param;
} GMPFOCUS;

struct GMPGROUP {               /* 0x34 bytes */
    unsigned magic;             /* +0x00 GMP_MAGIC */
    int cap;                    /* +0x04 */
    int count;                  /* +0x08 */
    GMPADDR **items;            /* +0x0c */
    GMPADDR *focus;             /* +0x10 */
    void *user;                 /* +0x14 */
    GMPADDR *addr;              /* +0x18 the group's own '&DLG' address (user data = this group) */
    unsigned flags;             /* +0x1c GMPS_* of a screen */
    float timer;                /* +0x20 seconds left, run by the default procedure on GMP_TIMER */
    int timerMsg;               /* +0x24 sent to the group's address when the timer runs out, 0 = off */
    void *timerParam;           /* +0x28 */
    int timerBusy;              /* +0x2c the timer holds a busy count */
    int busy;                   /* +0x30 > 0: the game's pre-procedure swallows input to the group */
};

/* a posted message (queue ring) or a timer */
typedef struct GMPMSG {         /* 0x2c bytes */
    unsigned fromId;            /* +0x00 */
    int fromNmb;                /* +0x04 */
    GMPADDR *from;              /* +0x08 */
    unsigned toId;              /* +0x0c */
    int toNmb;                  /* +0x10 */
    GMPADDR *to;                /* +0x14 */
    int msg;                    /* +0x18 0 = free timer */
    unsigned flags;             /* +0x1c 0x10000000 the timer also runs while gmp is idle */
    void *param;                /* +0x20 */
    float time;                 /* +0x24 timers: seconds left */
    void *buf;                  /* +0x28 copy of the data (gmpInit dataSize bytes) */
} GMPMSG;

typedef struct GMPANIM {        /* 0x70 bytes per address slot */
    int always;                 /* +0x00 runs while gmp is idle */
    float from[4];              /* +0x04 rectangle animation (nothing in the game starts one) */
    float to[4];                /* +0x14 */
    float time;                 /* +0x24 */
    float length;               /* +0x28 */
    int endMsg;                 /* +0x2c */
    struct {                    /* +0x30 colour bytes 0..3 (B, G, R, A) */
        unsigned char from;
        unsigned char to;
        unsigned char pad[2];
        float time;
        float length;
        int endMsg;
    } chan[4];
} GMPANIM;

/* module state (0x710c9c - 0x710f10); exposed for the tests */
typedef struct GMPSTATE {
    GMPADDR *cacheAddr;         /* 0x710cb0 last gmpFindAddress hit */
    unsigned cacheId;           /* 0x710cac */
    int cacheNmb;               /* 0x710ca8 */
    int freeHint;               /* 0x710cb4 search for a free slot starts here */
    int hi;                     /* 0x710cb8 slots in use are below this */
    GMPADDR *focus[16];         /* 0x710cbc */
    GMPANIM *anims;             /* 0x710cfc */
    GMPGROUP *screens[100];     /* 0x710d00 */
    int nScreens;               /* 0x710e90 */
    int timerFree;              /* 0x710e94 search for a free timer starts here */
    int queueHead;              /* 0x710e98 */
    int timerHi;                /* 0x710e9c */
    int queueTail;              /* 0x710ea0 */
    int depth;                  /* 0x710ea4 broadcast nesting */
    float fpsTime;              /* 0x710ea8 */
    GMPADDR *slots;             /* 0x710eac */
    unsigned char *nmbUsed;     /* 0x710eb0 bitmap of gmpGetFreeNmb */
    int idle;                   /* 0x710eb4 */
    int nTimers;                /* 0x710eb8 */
    float time;                 /* 0x710ebc */
    GMPPROFILEPROC profile;     /* 0x710ec0 */
    unsigned frames;            /* 0x710ec4 */
    int classCap;               /* 0x710ec8 */
    GMPERRPROC errProc;         /* 0x710ecc */
    GMPADDR **sorted;           /* 0x710ed0 addresses in priority order */
    int stopped;                /* 0x710ed4 */
    float dt;                   /* 0x710ed8 seconds of this frame */
    unsigned state;             /* 0x710edc 1 initialised, 2 sorted list stale, 4 post procedure disabled */
    GMPPOSTPROC postProc;       /* 0x710ee0 */
    GMPCLASS *classes;          /* 0x710ee4 */
    int queueSize;              /* 0x710ee8 */
    int nClasses;               /* 0x710eec */
    int count;                  /* 0x710ef0 addresses in use */
    GMPPREPROC preProc;         /* 0x710ef4 */
    GMPMSG *queue;              /* 0x710ef8 */
    GMPMSG *timers;             /* 0x710efc */
    int cap;                    /* 0x710f00 address slots */
    int dataSize;               /* 0x710f04 */
    unsigned char *data;        /* 0x710f08 */
    float fps;                  /* 0x710f0c */
} GMPSTATE;
extern GMPSTATE g_gmp;

/* system */
int gmpInit(int nAddr, int nQueue, int nTimers, int dataSize);                      /* 0x440bd0 */
int gmpTerm(void);                                                                  /* 0x440e80 */
int gmpVersion(void);                                                               /* 0x440e40 */
void gmpID2Str(unsigned id, char *out);                                             /* 0x440e50 */
void gmpRegisterProfileCB(GMPPROFILEPROC cb);                                       /* 0x440f90 */
GMPPREPROC gmpSetPreProc(GMPPREPROC proc);                                          /* 0x441230 */
GMPPOSTPROC gmpSetPostProc(GMPPOSTPROC proc);                                       /* 0x441250 */
GMPERRPROC gmpRegisterErrorProc(GMPERRPROC proc);                                   /* 0x441270 */
void gmpDisablePostProc(void);                                                      /* 0x441290 */
int gmpIsSystemMessage(int msg, void *a, void *b, void *c, void *d, void *e);       /* 0x4412b0 */
void gmpStopGMP(void);                                                              /* 0x441170 */
void gmpResumeGMP(void);                                                            /* 0x4411a0 */
int gmpIsGMPStopped(void);                                                          /* 0x4411d0 */
void gmpSetGMPIdle(void);                                                           /* 0x4411e0 */
void gmpClearGMPIdle(void);                                                         /* 0x4411f0 */
int gmpIsGMPIdle(void);                                                             /* 0x441210 */
void gmpSetElapsedTime(unsigned ms, float minDt, float maxDt);                      /* 0x4407a0 */
void gmpCallFrame(unsigned ms, float minDt, float maxDt);   /* 0x440800; ms -1: 0.1 s, -2: keep dt */

/* classes */
int gmpInitClasses(int n);                                                          /* 0x440fa0 */
int gmpRegisterClass(unsigned id, const char *name, GMPPROC proc, int prio);        /* 0x440ff0 */
GMPCLASS *gmpFindClassName(const char *name, unsigned mode);                        /* 0x4410c0 */
GMPCLASS *gmpFindClassID(unsigned id);                                              /* 0x441130 */

/* addresses */
GMPADDR *gmpCreateAddress(unsigned id, int nmb, unsigned flags, GMPPROC proc, void *user, int prio); /* 0x43e2c0 */
GMPADDR *gmpCreateAddressParam(unsigned id, int nmb, unsigned flags, GMPPROC proc, void *user,
                               void *createParam, int prio);                        /* 0x43e300 */
void gmpDestroyAddress(unsigned id, int nmb);                                       /* 0x43e4c0 */
int gmpDestroyAddressPtr(GMPADDR *addr);                                            /* 0x43e4f0 */
int gmpGetFreeNmb(unsigned id);                                                     /* 0x43e650 */
GMPADDR *gmpFindAddress(unsigned id, int nmb);                                      /* 0x43e730 */
GMPADDR *gmpGetNextAddress(GMPADDR *addr, unsigned *id, int *nmb);                  /* 0x43e7b0 */
int gmpSetUserData(GMPADDR *addr, void *user);                                      /* 0x43e810 */
int gmpSetFocus(GMPADDR *addr, int slot, void *param);                              /* 0x43e850 */
GMPADDR *gmpGetFocus(int slot);                                                     /* 0x43e950 */
int gmpShowAddress(GMPADDR *addr, int show);                                        /* 0x43eac0 */
int gmpSetRect(GMPADDR *addr, const float *rect);                                   /* 0x43eb10 */
int gmpGetRect(GMPADDR *addr, float *rect);                                         /* 0x43eb60 */
int gmpSetColor(GMPADDR *addr, unsigned color);                                     /* 0x43eba0 */
unsigned gmpGetColor(GMPADDR *addr);                                                /* 0x43ebe0 */
int gmpStopRectAnim(GMPADDR *addr);                                                 /* 0x43ebf0 */
int gmpAnimColor(GMPADDR *addr, int chan, int from, int to, float length, int endMsg, int always); /* 0x43ec10 */
int gmpStopColorAnim(GMPADDR *addr);                                                /* 0x43ed30 */
int gmpIsVisible(GMPADDR *addr);                                                    /* 0x43f550 */
GMPGROUP *gmpGetGroup(GMPADDR *addr);                                               /* 0x43f530 */

/* messages */
int gmpSendMsg(GMPADDR *addr, int msg, void *param, GMPADDR *from);                 /* 0x440420 */
int gmpSendMsgId(unsigned id, int nmb, int msg, void *param, GMPADDR *from);        /* 0x440390 */
int gmpBroadcastEx(unsigned id, int msg, void *param, unsigned flags, GMPADDR *from,
                   unsigned *failId, int *failNmb);                                 /* 0x440560 */
int gmpBroadcastId(unsigned id, int msg, void *param, unsigned flags);              /* 0x440500 */
int gmpBroadcast(int msg, void *param, unsigned flags, GMPADDR *from, unsigned *failId, int *failNmb); /* 0x440530 */
int gmpBroadcastMsg(int msg, void *param, unsigned flags);                          /* 0x4404e0 */
int gmpPostMsg(GMPADDR *addr, int msg, const void *data, int size, GMPADDR *from);  /* 0x43fde0 */
int gmpSetTimer(GMPADDR *addr, int msg, float time, const void *data, int size, GMPADDR *from,
                int always);                                                        /* 0x43fed0 */
int gmpKillTimer(GMPADDR *addr, int msg);                                           /* 0x440040 */

/* groups and screens */
GMPGROUP *gmpGroupCreate(int cap, unsigned flags, GMPPROC proc, void *createParam, void *user, int prio); /* 0x43f030 */
int gmpGroupDestroy(GMPGROUP *g, int destroyMembers);                               /* 0x43f110 */
int gmpGroupAdd(GMPGROUP *g, GMPADDR *addr);                                        /* 0x43f1c0 */
GMPADDR *gmpGroupCreateMember(GMPGROUP *g, unsigned id, int nmb, unsigned flags);   /* 0x43f250 */
GMPADDR *gmpGroupFind(GMPGROUP *g, unsigned id, int nmb);                           /* 0x43f310 */
int gmpGroupSetFocus(GMPGROUP *g, GMPADDR *addr);                                   /* 0x43f3a0 */
int gmpGroupSetFocusId(GMPGROUP *g, unsigned id, int nmb);                          /* 0x43f420 */
GMPADDR *gmpGroupGetFocus(GMPGROUP *g, unsigned *id, int *nmb);                     /* 0x43f4b0 */
int gmpGroupSendMsg(GMPGROUP *g, int msg, void *param, GMPADDR *from);              /* 0x43f4f0 */
int gmpGroupSetSelectable(GMPGROUP *g, GMPADDR *addr, int on);                      /* 0x43f5a0 */
GMPADDR *gmpGroupNext(GMPGROUP *g, GMPADDR *addr);                                  /* 0x43f660 */
GMPADDR *gmpGroupPrev(GMPGROUP *g, GMPADDR *addr);                                  /* 0x43f6f0 */
int gmpGroupBroadcast(GMPGROUP *g, int msg, void *param, unsigned flags, GMPADDR *from); /* 0x43f780 */
GMPADDR *gmpGroupHitTest(GMPGROUP *g, const float *pt, int selectable);             /* 0x43f870 */
int gmpGroupBusy(GMPGROUP *g);                                                      /* 0x43f9e0 */
int gmpGroupUnbusy(GMPGROUP *g);                                                    /* 0x43fa00 */
int gmpGroupIsBusy(GMPGROUP *g);                                                    /* 0x43fa30 */
GMPGROUP *gmpPushScreen(GMPPROC proc, void *param, unsigned flags);                 /* 0x43fa50 */
GMPGROUP *gmpGetTopScreen(void);                                                    /* 0x43fb20 */
int gmpPopScreen(GMPGROUP *g, int destroyMembers, int pop, int notify);             /* 0x43fb40 */
void gmpCloseScreens(int all);                                                      /* 0x43fc20 */
int gmpGroupDefProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self); /* 0x43fc70 */

/* test support: zero the module state, like a fresh process */
void gmpResetState(void);

#endif
