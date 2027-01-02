/* The engine's NET layer (RCCARS.exe 0x4969c0 .. 0x49a730) rebuilt on our own UDP transport (src\net\net.c), the
 * session / player TLV containers (src\net\nettlv.c) and the rebuild's network switches (src\net\netinst.c).
 *
 * The original is a layer over IDirectPlay8Peer (full mesh, DirectPlay worker threads that only queue events, a
 * pump on the game thread). The rebuild keeps the layer's API and semantics - the same functions (names from the
 * original's log strings, addresses from protocol_notes.md), the same game events 1 .. 7, the same send flags,
 * the 0x400-byte payload limit - but every message goes through one UDP socket and a star topology through the
 * host: "modern (own UDP transport)" marks every difference from DirectPlay. No cross-play with RCCARS.exe. */
#ifndef NET_H
#define NET_H

#include <stddef.h>
#include <stdint.h>                 /* intptr_t (MSVC has it in stddef.h) */

#define NET_MAX_PLAYERS 8           /* the original's 8 player slots per session (0x498460) */
#define NET_MAX_PAYLOAD 0x400       /* 0x4978c0's default user data size (netPlayerSendTo refuses more) */
#define NET_MAX_SESSIONS 16         /* the enumeration's session slots (0x149302c) */
#define NET_MAX_DATA 0x200          /* a session's / player's TLV buffer (gmRaceNetInit 0x4a76e0: 0x200 each) */

/* netPlayerSendTo's flags (the original's DPNSEND_* bits, 0x4986d0) */
#define NETSEND_GUARANTEED 0x08
#define NETSEND_NONSEQ 0x10
#define NETSEND_NOLOOPBACK 0x20

/* the game events of the pump (0x498860 -> the callback set by 0x4920c0) */
enum {
    NETEV_SESSION = 1,              /* an enumerated session answered / the own session's data changed */
    NETEV_CONNECT = 2,              /* the connect finished (netSessionGetConnectSt) */
    NETEV_TERMINATE = 3,            /* the session ended; b = reason */
    NETEV_PLAYER_CREATE = 4,        /* a = the player */
    NETEV_PLAYER_DESTROY = 5,       /* a = the player, b = reason */
    NETEV_PLAYER_INFO = 6,          /* a = the player */
    NETEV_RECEIVE = 7               /* a = the sender, b = the receive time (ms); data: netSessionGetRecieveData* */
};

/* the reasons of NETEV_TERMINATE / NETEV_PLAYER_DESTROY (0x49a1a0 / 0x4983b0) */
enum { NETR_OTHER = 0, NETR_HOSTKILLED = 1, NETR_TERMINATED = 2, NETR_LOST = 3, NETR_NORMAL = 4 };
/* netSessionGetConnectSt (0x499a30) */
enum { NETCONN_ERROR = 0, NETCONN_ESTABLISHED = 1, NETCONN_REFUSED = 2, NETCONN_PENDING = 3 };

typedef struct NETPLAYER NETPLAYER;
typedef struct NETSESSION NETSESSION;

#define NET_TO_ALL ((NETPLAYER *)(intptr_t)-1)  /* the original's DPNID 0 / the GM layer's -1: every player */

typedef void (*NETEVENTCB)(int type, NETSESSION *s, intptr_t a, intptr_t b);

/* ---- the system ---- */
int netSystemInit(void);                                    /* 0x4978c0 */
void netSystemTerm(void);                                   /* 0x497bd0 */
int netLocalAddrCount(void);                                /* 0x497c40 */
const char *netLocalAddr(int i);                            /* 0x497c60 */
int netSetAddress(const char *host, int port);              /* 0x492360 -> 0x498d90: the host name and port of the
                                                             * next netEnumSessionsBegin / netSessionStart */
/* ---- the pump (0x498840, 0x498860, 0x498a00) ---- */
void netPoolUpdate(void);                                   /* 0x498840: the transport's frame */
void netKeepAlive(void);            /* modern: the peers pinged during a long piece of main-thread work (no reading) */
int netPoolPopMsg(int *type, NETSESSION **s, intptr_t *a, intptr_t *b);    /* 0x498860 + 0x498a00 */

/* ---- sessions ---- */
int netSessionStart(int maxPlayers, const char *name, const void *data, int size);  /* 0x4994e0 (host) */
int netEnumSessionsBegin(int retry);                        /* 0x497240 */
void netEnumSessionsCancel(void);                           /* 0x4973b0 */
int netSessionConnectBegin(NETSESSION *s);                  /* 0x4996d0 (0x492240) */
void netSessionConnectCancel(NETSESSION *s);                /* 0x499870 */
void netSessionEnd(NETSESSION *s);                          /* 0x499900 */
NETSESSION *netSessionGetActive(void);                      /* 0x4994b0 */
int netSessionGetConnectSt(NETSESSION *s);                  /* 0x499a30 */
unsigned netSessionGetLatencyMS(NETSESSION *s);             /* 0x499aa0 */
int netSessionGetNCurPlayers(NETSESSION *s);                /* 0x499af0 */
int netSessionGetNMaxPlayers(NETSESSION *s);                /* 0x499b50 */
const char *netSessionGetName(NETSESSION *s);               /* 0x499bb0 */
const char *netSessionGetVersion(NETSESSION *s);    /* modern: an enumerated host's RcCarsRe version ("" 0.2.1-) */
int netSessionVersionOk(NETSESSION *s);             /* modern: the same version as this exe (joinable) */
int netSessionGetDataSize(NETSESSION *s);                   /* 0x499c30 */
void *netSessionGetDataPointer(NETSESSION *s, int size);    /* 0x499c90 */
int netSessionSetData(NETSESSION *s, const void *data, int size);   /* 0x499cf0 (host: SetApplicationDesc) */
NETPLAYER *netSessionGetPlayerLocal(NETSESSION *s);         /* 0x499e20 */
int netSessionGetRecieveDataSize(NETSESSION *s);            /* 0x499e70 */
void *netSessionGetRecieveDataPointer(NETSESSION *s);       /* 0x499ec0 */
int netSessionIsHost(void);                                 /* rebuild only */
unsigned netSessionId(void);                                /* rebuild only (the join secret's session id) */
int netSessionHostAddress(char *out, int size);             /* rebuild only: a client's host "address:port" */
/* ---- modern: Internet play (src\net\netupnp.c) ---- */
void netUpnpStart(int port);                /* the host started: the UPnP mapping on a worker thread */
void netUpnpStop(int wait);                 /* the session ended / the exit: our mapping removed */
int netUpnpAddress(char *out, int size);    /* the router's address once the port is mapped, else 0 */
void netUpnpFrame(void);                    /* the result shown to the host (once) */
int netJoinSecret(char *out, int size);     /* "rcre1:<address>:<port>:<session id>" of the session, 0: none */
int netParseSecret(const char *secret, char *addr, int size, int *port);
void netRequestJoin(const char *secret);    /* a join from outside (Discord), started from the main menu */
void netJoinFrame(void);
void netJoinDone(void);                     /* the outside join reached the lobby or failed */

/* ---- players ---- */
int netPlayerSetData(NETPLAYER *p, const void *data, int size, int unused, int flags);  /* 0x497f80 (own) */
int netPlayerGetDataSize(NETPLAYER *p);                     /* 0x4981e0 */
void *netPlayerGetDataPointer(NETPLAYER *p, int size);      /* 0x498230 */
int netPlayerKill(NETPLAYER *p);                            /* 0x4982b0 */
unsigned netPlayerGetLatency(NETPLAYER *p);                 /* 0x498330 ms (player + 0x10) */
int netPlayerSend(NETPLAYER *to, const void *data, int size, unsigned flags, unsigned timeoutMs);  /* 0x498280 */
int netPlayerSendTo(NETPLAYER *to, const void *data, int size, unsigned flags, unsigned timeoutMs); /* 0x4986d0 */
int netPlayerIsValid(const NETPLAYER *p);                   /* 0x4985f0 (netPlayerCheck) */
int netPlayerId(const NETPLAYER *p);                        /* rebuild only: the wire id (host 1) */
/* modern (server features): a player's address / client id (the host knows them), the admission test of a HELLO,
 * the text of the last REFUSE */
int netPlayerAddress(const NETPLAYER *p, char *out, int size);
unsigned netPlayerClientId(const NETPLAYER *p);
typedef int (*NETADMITCB)(const char *address, unsigned clientId, const char *hwid, const char *macid,
                          const char *name, char *why, int size);
void netPlayerHwid(const NETPLAYER *p, char *hwid, char *macid);    /* the hex fingerprints (65 bytes each) */
void netSetAdmit(NETADMITCB cb);
const char *netRefuseText(void);

/* ---- TLV containers (0x49a2f0 .. 0x49a500; src\net\nettlv.c). Layout as the original: a 12-byte header
 * {u32 capacity, u32 used, u32 ptr} then entries [u32 FourCC][u32 len][data]; the whole buffer, header included,
 * is what goes over the wire. Modern (x64): the header's ptr field is never stored (always 0 in the buffer); the
 * entries are reached as base + 12, which 0x49a500 always sets it to. */
typedef struct NETTLV {
    unsigned cap;                   /* +0x00 the data bytes (the buffer's size less 12) */
    unsigned used;                  /* +0x04 */
    unsigned ptr;                   /* +0x08 (the original: base + 12; the rebuild: 0) */
} NETTLV;
NETTLV *netTlvCreate(unsigned size);                        /* 0x49a2f0 */
void netTlvFree(NETTLV *t);                                 /* 0x535930 */
void netTlvClear(NETTLV *t);                                /* 0x49a340 */
void *netTlvGetBuffer(NETTLV *t, int *size);                /* 0x49a350 */
NETTLV *netTlvAttach(void *buf, int size);                  /* 0x49a370: a received buffer, its header checked */
void *netTlvFind(NETTLV *t, unsigned tag, unsigned *len);   /* 0x49a3a0 */
int netTlvAdd(NETTLV *t, unsigned tag, const void *data, unsigned len);     /* 0x49a400 */
int netTlvGet(NETTLV *t, unsigned tag, void *out, unsigned len, unsigned *got);  /* 0x49a490 */

/* ---- the rebuild's switches (src\net\netinst.c; RcCarsRe.ini [Network] / [Discord] Net*, env test aids) ---- */
typedef struct NETCFG {
    int port;                       /* NetPort: the host's game port (default 2302; an instance adds N - 1) */
    int discoveryPort;              /* NetDiscoveryPort: the LAN discovery port (default 2301) */
    int bindLoopback;               /* NetBind=loopback: every socket on 127.0.0.1 (no LAN, no firewall prompt) */
    char bindAddr[64];              /* NetBind=<address>: a specific local address; "" = any */
    int instance;                   /* -instance N / RCCARSRE_INSTANCE (0 = off; 1 .. 16) */
    int winX, winY;                 /* the instance overlay's window position */
    int simLoss;                    /* RCCARSRE_NETLOSS: per cent of the sent datagrams dropped (test aid) */
    int simDelay, simJitter;        /* RCCARSRE_NETDELAY / RCCARSRE_NETJITTER: ms added to each datagram */
    char autoMode[128];             /* RCCARSRE_NETAUTO=host | join:<address>[:port] (test aid) */
    char playerName[0x10];          /* PlayerName: player 1's displayed name ("" = the profile's) */
    char playerName2[0x10];         /* PlayerName2: the split screen's player 2 ("" = the original's) */
    int votes, voteTime, voteCooldown, voteKick, voteMap, voteKickMin;  /* NetVotes, NetVoteTime, NetVoteCooldown, NetVoteKick,
                                                            * NetVoteMap (modern server features) */
    unsigned clientId;              /* the random per-install id (<exe>\NetClientId[_instN].txt) */
    char hwid[65], macid[65];       /* the SHA-256 hardware fingerprints (hex; netinst.c), never the raw values */
    int chatLog;
    int chatKey;                    /* ChatKey: the in-race chat's key (a DirectInput scan code; default Z 0x2c) */
    char chatKeyName[16];           /* its name as typed in the ini (the race's hint) */
    char chatKeyChar;               /* its character (swallowed when it opens the line), 0 for a function key */                    /* NetChatLog: the host's chat log (Logs\chat_<date>.log) */
    char sessionName[0x40];         /* NetSessionName: the hosted session's name ("" = Network\sessionName) */
    int carChoice;                  /* NetCarChoice: the lobby's Car setup lets the car and parts be chosen (the
                                     * original: only the skin, the car reset to the first) */
    int steamProfile;               /* SteamProfile: the Steam name and picture in a network game (netface.c) */
    int upnp;                       /* NetUPnP: the host maps its UDP port on the router (netupnp.c) */
    int serverList;                 /* NetServerList: the join screen asks the internet list's games too (netlist.c) */
    int discordJoin;                /* NetDiscordJoin: the Discord activity carries the join secret / invites */
    int discordAutoAccept;          /* NetDiscordAutoAccept: Discord's "Ask to join" accepted at once */
    int autoJoinOnly;               /* (a join from outside: the test aid's join without its Ready / Race) */
} NETCFG;
extern NETCFG g_netCfg;
void netInstanceInit(const char *cmdLine);  /* before the log opens: the instance switch */
void netCfgLoad(void);                      /* after modernLoad: the ini's Net* keys and the instance overlay */
const char *netInstanceLogName(void);       /* "game_dbg.log" or "game_dbg_N.log" */
int netInstanceSkipCheck(void);             /* 1: gmCheckInstance is skipped */
int netGamePort(void);                      /* the port the host binds (NetPort + instance - 1) */
/* the displayed name of player 0 / 1: PlayerName / PlayerName2, else profile (a display name only) */
const char *playerDisplayName(int player, const char *profile);
/* the name others see: PlayerName, else (-instance N >= 2) "<profile> N", else 0 and out untouched */
int netDisplayName(const char *profile, char *out, int size);

#endif
