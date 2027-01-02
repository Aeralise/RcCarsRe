/* The game's network layers over the engine's NET layer (src\net\gmnet.c):
 *  - 'GNET' and the GM_NET message table (RCCARS.exe 0x491c40 .. 0x492b40): net ids -> gmp messages;
 *  - gmRaceNet (0x4a76e0 .. 0x4a8b10): the session settings, the players' records, their TLVs, the game events'
 *    gmp broadcasts (0x4a8470) and the timed, latency compensated messages (0x4a8350);
 *  - 'GSRV', the host's bundler (0x4a6240 .. 0x4a6920, net id 4), and the network clock of 'GSYS' (0x4a0d90 ..). */
#ifndef GMNET_H
#define GMNET_H

#include <basetsd.h>
#include "net.h"

struct GMPADDR;
struct GMPGROUP;
struct PLAYER;

typedef struct GMNETMSG {           /* the gmp parameter of a table message (0x492600: 0x18 bytes in the original) */
    unsigned netId;                 /* +0x00 */
    void *data;                     /* +0x04 the payload (NULL when there is none) */
    unsigned size;                  /* +0x08 */
    NETPLAYER *sender;              /* +0x0c */
    unsigned latency;               /* +0x10 the sender's latency in ms (0x498330) */
    unsigned time;                  /* +0x14 the receive time in ms */
} GMNETMSG;

typedef struct GSRVPART {           /* GSRV's gmp 0x25b parameter (0x4a67b0) */
    unsigned char len;              /* +0x00 */
    unsigned char pad[3];
    const void *data;               /* +0x04 */
} GSRVPART;

/* ---- GNET / GM_NET (src\net\gmnet.c) ---- */
int gmNetCreateAddress(void);                                   /* _GM_INIT_SYS_ADDR_NETWORK: 'GNET' 0x491c40 */
int gmNetOn(void);                                              /* 0x1490884: NET_Init was 1 */
int gmNetSetCallback(NETEVENTCB cb);                            /* 0x4920c0 */
int gmNetRegister(int netId, int msg, struct GMPADDR *a);       /* 0x491d60 */
int gmNetRegisterClass(int netId, int msg, int cls);            /* 0x491ec0 (a broadcast to the classes) */
int gmNetUnregisterClass(int cls);                              /* 0x491f50 */
int gmNetUnregisterClass(int cls);                              /* 0x491f50 */
int gmNetUnregister(struct GMPADDR *a);                         /* 0x491e00 */
int gmNetSend(NETPLAYER *to, int netId, const void *data, int size, unsigned flags, unsigned timeoutMs); /* 0x491ff0 */
int gmNetSend0(NETPLAYER *to, int netId, const void *data, int size, unsigned flags);  /* 0x492090 */
void gmNetEnd(void);                                            /* 0x4920e0 */
int gmNetHost(const void *data, int size);                      /* 0x492100 */
int gmNetSearch(void);                                          /* 0x4921b0 */
void gmNetSearchCancel(void);                                   /* 0x492230 */
int gmNetConnect(NETSESSION *s);                                /* 0x492240 */
void gmNetConnectCancel(void);                                  /* 0x492260 */
int gmNetDefaults(void);                                        /* 0x492280 (and the Multiplayer part of 0x4e27d0) */
void gmNetPump(void);                                           /* 0x4924e0 */

/* ---- gmRaceNet ---- */
typedef struct NETREC {             /* a player's record: 0x38 bytes, 6 at 0x149e044, the count at 0x149e194 */
    int type;                       /* +0x00 1 the local player, 2 a remote one */
    char name[0x10];                /* +0x04 'NAME' */
    int colour;                     /* +0x14 'COLR' the chat colour */
    int car;                        /* +0x18 '_CAR' 0 .. 2 */
    int skin;                       /* +0x1c 'SKIN' */
    int tires;                      /* +0x20 'TYRE' */
    int boost;                      /* +0x24 '_BST' */
    int reson;                      /* +0x28 '_RES' */
    unsigned flags;                 /* +0x2c '_RDY': 1 ready, 2 loaded and waiting for the sync, 4 in the start
                                     * hand-shake; 0x10000 kicked (the lobby, not sent) */
    int slot;                       /* +0x30 the start slot (-1 unknown; not sent) */
    NETPLAYER *player;              /* +0x34 (not sent; modern x64: a pointer, the original a DPNID slot pointer) */
    char look[32];                  /* (modern, 2026-12-04) 'LOOK': the added car / body the player drives (a mod's
                                     * id, modcars.c), "" the game's car; an original peer sends none */
    char mskin[80];                 /* (modern, 2026-12-10) 'MSKN': a mod's registered skin as its texture names
                                     * (modcars.h modSkinNetId), all 0 none: SKIN's paint */
    char steam[0x40];               /* (modern, 2026-12-29) 'STNM': the Steam name (UTF-8), "" none: NAME */
    int cp;                         /* (modern, 2027-01-02) 'CPAG': the code page of NAME and of the chat lines, 0 unknown */
} NETREC;

typedef struct NETSETTINGS {        /* 0x149e010 .. 0x149e043 */
    int track;                      /* +0x00 'TRID' 0 .. 9 (Multiplayer\mapCode) */
    int laps;                       /* +0x04 'NLAP' */
    int carOn[3][2];                /* +0x08 'CAR1' / 'DET1' .. 'CAR3' / 'DET3': car n allowed, its max upgrade */
    int maxLag;                     /* +0x20 'MLAG' ms */
    int maxPlayers;                 /* +0x24 Network\maxPlayersNum */
    int bps;                        /* +0x28 'BPSL' 0 .. 4 */
    int start;                      /* +0x2c the host's start of the race sync is pending (0x4a8010) */
    int wait;                       /* +0x30 'WAIT' 1 while the race runs */
} NETSETTINGS;

extern NETSETTINGS g_netSet;
extern NETREC g_netRec[6];
extern int g_netRecCount;

int gmRaceNetInit(void);                                        /* 0x4a76e0 */
void gmRaceNetTerm(void);                                       /* 0x4a77a0 */
int gmRaceNetResetFlags(void);                                  /* 0x4a7750 */
int gmRaceNetLoadSession(void);                                 /* 0x4a7800 */
int gmRaceNetSaveSession(void);                                 /* 0x4a7920 */
int gmRaceNetLocal(struct PLAYER *p);                           /* 0x4a7a20 */
int gmRaceNetLocalEnd(struct PLAYER *p);                        /* 0x4a7b20 */
int gmRaceNetSaveLocal(struct PLAYER *p);                       /* 0x4a7b80 */
void gmRaceNetKeepLocal(void);                                  /* 0x4a7c30 */
int gmRaceNetCarsOk(int all);                                   /* 0x4a7c40 */
void gmRaceNetSetCar(int car);                                  /* 0x4a7cb0 */
int gmRaceNetGetCar(int i);                                     /* 0x4a7cc0 */
void gmRaceNetSetPart(int k, int v);                            /* 0x4a7df0 (k: 0 boost, 1 reson, 2 tires, 3 skin) */
void gmRaceNetSetParts(const int *v);                           /* 0x4a7e40 {boost, reson, tires, skin} */
void gmRaceNetSetCarRule(int n, int on, int det);               /* 0x4a8140 */
void gmRaceNetSetCarRules(const int *on, const int *det);       /* 0x4a8170 */
int gmRaceNetCarAllowed(int n);                                 /* 0x4a81b0 */
int gmRaceNetCarMaxUpgrade(int n);                              /* 0x4a81c0 */
void gmRaceNetSetSlot(int i, int slot);                         /* 0x4a7ce0 */
int gmRaceNetGetSlot(int i);                                    /* 0x4a7d00 */
int gmRaceNetGetColour(int i);                                  /* 0x4a7d50 */
const char *gmRaceNetName(int i);                               /* 0x4a7dd0 */
const char *gmRaceNetShownName(int i);      /* modern: the host's name with "[HOST] " (display only) */
int gmRaceNetGetPart(int i, int k);                             /* 0x4a7ea0 (k: 0 boost, 1 reson, 2 tires, 3 skin) */
void gmRaceNetSetReady(int on);                                 /* 0x4a7f30 */
int gmRaceNetIsReady(int i);                                    /* 0x4a7f50 */
void gmRaceNetSetLoaded(int on);                                /* 0x4a7f70 */
int gmRaceNetIsLoaded(int i);                                   /* 0x4a7f90 */
int gmRaceNetSetLaps(int laps);                                 /* 0x4a7fb0 */
int gmRaceNetGetLaps(void);                                     /* 0x4a7fe0 */
/* (modern, 2026-12-03: the host's weather in the session TLV 'WTHR', weather.c WEATHER_*; a session without it
 * - an original host - is clear) */
/* (modern, 2026-12-04, the user: multiplayer with the extension mod) the local player's added car / body by its id
 * ("" the game's car; published in the player's 'LOOK'), a record's */
void gmRaceNetSetLook(const char *id);
const char *gmRaceNetGetLook(int i);
/* (modern, 2026-12-10) the local player's registered skin (id: MODSKIN_NETID bytes, NULL none; published with the next
 * gmRaceNetSetPart / SetParts), a record's (all 0: none) */
void gmRaceNetSetSkinId(const char *id);
const char *gmRaceNetGetSkinId(int i);
int gmRaceNetSetWeather(int w);
int gmRaceNetGetSync(void);         /* modern: the session's host sends the added sync (netsync.c; the host: 1) */
int gmRaceNetGetWeather(void);
/* modern (2026-12-10): the host's mods' versions (the session's 'MVER', modfs.h mod.ini) against this machine's */
#define MVER_MAX 160                /* the session's 'MVER' list at most (the session TLV holds NET_MAX_DATA) */
#define MVER_DIFFS 4
typedef struct MODVERDIFF {
    char name[64];                  /* the mod */
    char host[24], here[24];        /* the versions ("" here: none) */
    int missing;                    /* the mod is not loaded here */
} MODVERDIFF;
int gmRaceNetModDiffs(const MODVERDIFF **out);  /* a client's mismatches (0: none, or not a client) */
int gmRaceNetGetBps(void);                                      /* 0x4a7ff0 */
int gmRaceNetCount(void);                                       /* 0x4a8000 */
int gmRaceNetSetStart(int on);                                  /* 0x4a8010 */
int gmRaceNetGetStart(void);                                    /* 0x4a8020 */
void gmRaceNetSetWait(int on);                                  /* 0x4a8030 */
NETPLAYER *gmRaceNetPlayer(int i);                              /* 0x4a80a0 */
NETREC *gmRaceNetRec(int i);                                    /* 0x4a80d0 */
int gmRaceNetSetTrack(int track);                               /* 0x4a8100 */
int gmRaceNetGetTrack(void);                                    /* 0x4a8130 */
int gmRaceNetSetMode(const char *id);       /* modern (game modes in the network): the session's mode, "" the race */
const char *gmRaceNetGetMode(void);
void gmRaceNetSendPlayer(void);                                 /* 0x4a8300 */
int gmRaceNetTimed(int netId, int baseMs, int arg);             /* 0x4a8350 */
void gmRaceNetTimed0(int netId, int baseMs);                    /* 0x4a8330 */
void gmRaceNetHandshakeOn(void);                                /* 0x4a8400 */
void gmRaceNetHandshakeOff(void);                               /* 0x4a8430 */
int gmRaceNetInHandshake(int i);                                /* 0x4a8450 */
void gmRaceNetEvent(int type, NETSESSION *s, intptr_t a, intptr_t b);   /* 0x4a8470 */
void gmRaceNetSendSession(NETSESSION *s);                       /* 0x4a87c0 */
int gmRaceNetIndexOf(NETPLAYER *p);                             /* 0x4a89b0: -1 when not found */
void gmRaceNetDescribe(char *out, int size);                    /* rebuild only: the log's one-line state */

/* ---- GSRV (0x4a6240 ..) and the network clock (GSYS 0x4a0d90, 0x4a0ec0, 0x4a0e90) ---- */
int gsrvCreateAddress(void);                                    /* 'GSRV' (0x4a6500) */
void gsrvBegin(void);                                           /* 0x4a6690 (GSRV 0x6d) */
void gsrvEnd(void);                                             /* 0x4a66e0 (GSRV 0x6e) */
void gsrvRegister(struct GMPADDR *a, int sendsPerSecond);       /* 0x4a6240 */
void gsrvQueue(struct GMPADDR *a, int len, const void *data, int guaranteed);  /* 0x4a63a0 */
void gsrvSetRate(struct GMPADDR *a, int sendsPerSecond);        /* 0x4a62f0 */
void gsrvFrame(float dt);                                       /* GSRV 0x80: 0x4a6740 then 0x4a68a0 */
void gsrvStarted(void);                                         /* 0x4a6730 (GSRV 0x3f7) */
void netClockBegin(void);                                       /* 0x4a0d90 (GSYS 0x6d: the clock registered) */
float netClockGet(void);                                        /* 0x4a0e90's mode 8 value (0x1499a5c) */
void netClockReset(void);                                       /* 0x4a0e20's mode 8 part */
void netClockFrame(float dt, float hostClock);                  /* 0x4a0ec0's network parts */

/* ---- modern (server features, src\net\netadmin.c) ---- */
void netChatSubmit(const char *text);           /* a typed line: "/command" or a chat line */
void netChatLog(const char *fmt, ...);          /* the host's chat log line (NetChatLog) */
void netChatLogLine(NETPLAYER *from, const char *text);
void netAdminRequest(const GMNETMSG *m);        /* net id 0xa on the host */
void netAdminNotice(const GMNETMSG *m);         /* net id 0xb */
UINT_PTR netAdminLostText(unsigned id);         /* the session-lost box's text with a kick's reason */
void netAdminLobby(void);                       /* the lobby is back: a pending map */
void netAdminFrame(float dt);
int netAdminAdmit(const char *address, unsigned clientId, const char *hwid, const char *macid, const char *name,
                  char *why, int size);
void netAdminSessionStart(void);
void netAdminSay(const char *text);             /* the host: a "[SERVER] ..." line to everybody */
/* the host (API 1.24, registerMode's tracks): the session's mode back to the race when it is not offered on the
 * session's track (a "[SERVER]" line says so); 1 when it changed */
int netAdminModeTrackCheck(void);
void netAdminLocal(const char *text);           /* a server-coloured line in the own chat only */
void netModeMsg(const GMNETMSG *m);             /* net id 0x20 (src\modern\netmode.c) */
int netAdminConsole(const char *line);         /* the host's -dev console (no "/"); 0: not a network command */                /* the bans file read */
int netChatTyping(void);                        /* the in-race input line is open */
void netChatFrame(struct GMPGROUP *raceScreen);
void netChatEnd(void);

/* ---- the screens (src\game\menunet.c) ---- */
int menuNetCreateProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);  /* 0x4ce4e0 */
int menuNetJoinProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);    /* 0x4cfa60 */
int menuNetLobbyProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);   /* 0x4d9bb0 */
void menuNetAutoMulti(struct GMPGROUP *g);      /* test aid RCCARSRE_NETAUTO on the Multiplayer screen */
int menuNetAutoResults(float dt, int host);     /* test aid: 1 = press "Race again" / 2 = "Back" on the results */

#endif
