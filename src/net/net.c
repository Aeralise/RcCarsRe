/* The engine's NET layer (RCCARS.exe 0x4969c0 .. 0x49a730) on our own UDP transport. Modern (own UDP transport):
 * the original is IDirectPlay8Peer (full mesh, TCP/IP service provider, its own worker threads); this file keeps the
 * layer's API, its game events and its send semantics and replaces DirectPlay by one non-blocking Winsock UDP socket
 * read on the game thread. research\network\network_map.md section 4 has the plan; the differences are listed in
 * research\reimpl\compatibility_notes.md (NETWORK).
 *
 * What stays as in the original:
 *  - the transport side only queues events (the original's DirectPlay callback 0x497de0 copies into the locked
 *    queue 0x1493534) and the pump 0x498860 / 0x498a00 hands them to the game, one by one, on the game thread;
 *  - the game events 1 .. 7 with their parameters (session, player, reason, receive data and time);
 *  - netPlayerSendTo's flags: G (guaranteed) 8, NS (non-sequential) 0x10, NL (no loop-back) 0x20; a send "to all"
 *    (DPNID 0) reaches the sender itself too unless NL; a send to the own player is delivered locally;
 *  - at most 0x400 bytes per message (0x4978c0), 8 player slots per session, 16 enumerated sessions;
 *  - the session's name, its maximum of players and its application data (the session TLV), the players' names and
 *    peer info data (the player TLV), the latency of each player (player + 0x10: the round trip / 2);
 *  - no host migration: the host leaving ends the session for everybody (reason 2, "terminated by server").
 * Modern (own UDP transport):
 *  - star topology through the host: a client sends everything to the host, which delivers it and forwards it to
 *    the other clients with the original sender's id (DirectPlay sends peer to peer); the latency of another client
 *    is its latency to the host plus ours (the host announces each player's latency once a second);
 *  - a reliable channel of our own: every guaranteed message has a 16-bit sequence number, is acknowledged by its
 *    receiver and resent after 1.5 x the round trip (at least 100 ms) until it is; delivered in order unless NS
 *    (a non-sequential one is delivered as it arrives, never twice). Unreliable messages are sent once;
 *  - control messages: HELLO (client, repeated every 0.3 s) -> WELCOME {player id, session} or REFUSE {reason};
 *    PEER_JOIN / PEER_LEAVE / PEER_INFO / SESSION_DATA / KICK / BYE over the reliable channel; PING / PONG every
 *    second; no datagram from a peer for 5 s -> the connection is lost (reason 3); a connect gives up after 5 s;
 *  - the server list: a client's query (to the LAN broadcast address of the discovery port, to the game ports of
 *    the instances on this PC and, with a server name typed in, to that address) is answered by every host with
 *    its session (name, players, maximum, TLV); the round trip of the answer is the session's latency;
 *  - a loss / delay simulator for tests (RCCARSRE_NETLOSS / NETDELAY / NETJITTER, off by default);
 *  - (0.2.2) the exe's version (version.h) in the HELLO and in the session answer: a host refuses a client of
 *    another version (REFUSE_VERSION with the reason's text, shown by every version's join screen), a client does not
 *    join a host of another one (a host of 0.2.1 or older sends none and does not check).
 * Packet: magic 'RCRE', protocol version, session id, sender id, type, then the type's body (see the P_* below).
 * Every size, id and length that comes from the network is checked; nothing from the network is ever a path. */
#include <winsock2.h>
#include <ws2tcpip.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "net.h"
#include "version.h"
#include "netlist.h"

#ifdef _WIN32
#pragma comment(lib, "ws2_32.lib")
typedef int SOCKLEN;                /* (the address length of recvfrom / getsockname) */
#else
typedef socklen_t SOCKLEN;
#endif

#define MAGIC 0x45524352u           /* the bytes "RCRE" */
#define PROTO_VERSION 1
#define HDR 12                      /* magic u32, version u16, session u32, sender u8, type u8 */
#define MAXPKT 1400
#define REL_WINDOW 64               /* reliable messages in flight per connection */
#define CONN_TIMEOUT 5000           /* ms without a datagram: the connection is lost */
#define CONNECT_TIMEOUT 5000
#define HELLO_EVERY 300
#define PING_EVERY 1000
#define QUERY_EVERY 1000
#define EVQ 256
#define LOCAL_PORTS 8               /* the instances' game ports probed on 127.0.0.1 */
#define NET_VERSION_LEN 16          /* RcCarsRe's version text with its zero (version.h) */

enum {                              /* packet types */
    P_QUERY = 1,                    /* client -> host: {u32 time} */
    P_INFO,                         /* host -> client: {u32 time, u32 session, u8 n, u8 max, u8 nameLen, name,
                                     * u16 size, data} */
    P_HELLO,                        /* client -> host: {u32 session, u8 nameLen, name, u16 size, data} */
    P_WELCOME,                      /* host -> client: {u8 your id, u8 max, u8 nameLen, name, u16 size, data} */
    P_REFUSE,                       /* host -> client: {u8 reason} */
    P_REL,                          /* {u16 seq, u8 kind, body} acknowledged */
    P_ACK,                          /* {u16 seq} */
    P_UNREL,                        /* {u8 kind, body} */
    P_PING,                         /* {u32 time} */
    P_PONG                          /* {u32 time} */
};
enum {                              /* kinds of P_REL / P_UNREL */
    K_GAME = 1,                     /* {u8 from, u8 to (0xff all), u8 flags, payload} */
    K_PEER_JOIN,                    /* {u8 id, u8 nameLen, name, u16 size, data} */
    K_PEER_LEAVE,                   /* {u8 id, u8 reason} */
    K_PEER_INFO,                    /* {u8 id, u16 size, data} */
    K_SESSION_DATA,                 /* {u8 max, u16 size, data} */
    K_KICK,                         /* {} */
    K_BYE,                          /* {u8 reason} */
    K_LATENCY                       /* {u8 n, n x {u8 id, u16 ms}} */
};
enum { REFUSE_FULL = 1, REFUSE_VERSION = 2, REFUSE_BANNED = 3 };  /* {u8 reason, u8 len, text} */

typedef struct PENDING {            /* a reliable message waiting for its acknowledgement */
    int used;
    unsigned short seq;
    int size;
    DWORD sent, first;
    unsigned char pkt[MAXPKT];
} PENDING;

typedef struct OOO {                /* a reliable message that came ahead of its turn */
    int state;                      /* 0 none, 1 kept for its turn, 2 delivered early (non-sequential) */
    unsigned short seq;
    int size;
    unsigned char body[MAXPKT];
} OOO;

typedef struct CONN {               /* one remote end: the host for a client, each client for the host */
    int used;
    struct sockaddr_in addr;
    unsigned short sendSeq, recvNext;
    PENDING pend[REL_WINDOW];
    OOO ooo[REL_WINDOW];
    DWORD lastRecv, lastPing;
    float rtt;                      /* ms, smoothed */
    int haveRtt;
} CONN;

struct NETPLAYER {                  /* the original's player slot (0x60 bytes, 8 per session) */
    int used;
    int id;                         /* wire id: the host 1, the clients 2 .. 8 */
    int local;
    char name[0x20];
    unsigned char data[NET_MAX_DATA];
    int dataSize;
    unsigned latency;               /* player + 0x10: ms (the round trip / 2) */
    unsigned hostLatency;           /* (a client: the latency the host announced for this player) */
    CONN *conn;                     /* the host's connection to this client (NULL elsewhere) */
    DWORD lastHello;
    unsigned clientId;              /* modern (server features): the HELLO's per-install id (the host) */
    char hwid[65], macid[65];       /* modern (server features): its hashed hardware fingerprints (hex) */
};

struct NETSESSION {                 /* the original's session slot (16 enumerated + the own one) */
    int used;
    int own;
    unsigned id;
    char name[0x80];
    int maxPlayers;
    int nPlayers;                   /* enumerated: as the host answered */
    unsigned char data[NET_MAX_DATA];
    int dataSize;
    unsigned latency;               /* enumerated: the answer's round trip in ms */
    char version[NET_VERSION_LEN];  /* enumerated (modern): the host's RcCarsRe version, "" 0.2.1 or older */
    struct sockaddr_in addr;        /* the host's game address */
    DWORD lastSeen;
    int connectSt;
    NETPLAYER players[NET_MAX_PLAYERS];
    unsigned char recv[NET_MAX_PAYLOAD];
    int recvSize;
};

typedef struct NETEVT {
    int type;
    NETSESSION *s;
    intptr_t a, b;
    int size;
    unsigned char data[NET_MAX_PAYLOAD];
} NETEVT;

typedef struct DELAYED {            /* the simulator's datagrams in flight */
    int used;
    DWORD at;
    struct sockaddr_in to;
    int size;
    unsigned char pkt[MAXPKT];
} DELAYED;

static int s_init;                  /* 0x1493100 .. : the system is up */
static SOCKET s_sock = INVALID_SOCKET;      /* the game socket */
static SOCKET s_disc = INVALID_SOCKET;      /* the host's discovery socket */
static int s_sockPort;
static char s_localAddr[16][0x40];  /* 0x1493100: the "Machine IP address" texts */
static int s_nLocalAddr;
static char s_serverName[0x80];     /* netSetAddress: the next enumeration's / host's address */
static int s_serverPort;
static NETSESSION s_own;            /* the session hosted or joined */
static NETSESSION s_enum[NET_MAX_SESSIONS];
static int s_isHost, s_enumOn;
static DWORD s_lastQuery, s_connectStart, s_lastHello, s_lastLatency;
static CONN s_hostConn;             /* a client's connection to the host */
static CONN s_conns[NET_MAX_PLAYERS];
static NETEVT s_evq[EVQ];
static int s_evHead, s_evCount;
static unsigned char s_localData[NET_MAX_DATA];
static int s_localDataSize;
static char s_localName[0x20];
static DELAYED s_delayed[256];
static int s_sent, s_recvd, s_dropped;
static NETADMITCB s_admit;          /* modern (server features): the host's admission test (bans) */
static char s_refuseText[0x80];

/* ---- small helpers ---- */

static void hexBytes(const char *hex, unsigned char *out)    /* 64 hex digits -> 32 bytes (0 when missing) */
{
    int i;
    for (i = 0; i < 32; i++) {
        unsigned v = 0;
        if (hex && strlen(hex) == 64)
            sscanf(hex + i * 2, "%2x", &v);
        out[i] = (unsigned char)v;
    }
}

static void bytesHex(const unsigned char *in, char *out)
{
    int i, zero = 1;
    for (i = 0; i < 32; i++) {
        sprintf(out + i * 2, "%02x", in[i]);
        zero &= in[i] == 0;
    }
    if (zero)
        out[0] = 0;
}

static DWORD now(void)
{
    return platTicksMs();
}

static void keepAliveStart(void);   /* (modern: the keep-alive thread, netKeepAlive) */
static void keepAliveStop(void);

static void put16(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
}

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static unsigned get16(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8;
}

static unsigned get32(const unsigned char *p)
{
    return (unsigned)p[0] | (unsigned)p[1] << 8 | (unsigned)p[2] << 16 | (unsigned)p[3] << 24;
}

static int sameAddr(const struct sockaddr_in *a, const struct sockaddr_in *b)
{
    return a->sin_addr.s_addr == b->sin_addr.s_addr && a->sin_port == b->sin_port;
}

static const char *addrText(const struct sockaddr_in *a)
{
    static char buf[4][32];
    static int k;
    char *t = buf[k++ & 3];
    inet_ntop(AF_INET, (void *)&a->sin_addr, t, 24);
    _snprintf(t + strlen(t), 8, ":%u", (unsigned)ntohs(a->sin_port));
    t[31] = 0;
    return t;
}

static int header(unsigned char *p, int type)
{
    put32(p, MAGIC);
    put16(p + 4, PROTO_VERSION);
    put32(p + 6, s_own.used ? s_own.id : 0);
    p[10] = (unsigned char)(s_isHost ? 1 : 0);
    if (s_own.used && !s_isHost) {
        NETPLAYER *me = netSessionGetPlayerLocal(&s_own);
        p[10] = (unsigned char)(me ? me->id : 0);
    }
    p[11] = (unsigned char)type;
    return HDR;
}

/* the datagram out (through the loss / delay simulator when it is on) */
static void rawSend(const struct sockaddr_in *to, const unsigned char *pkt, int size)
{
    if (s_sock == INVALID_SOCKET || size <= 0 || size > MAXPKT)
        return;
    if (g_netCfg.simLoss > 0 && rand() % 100 < g_netCfg.simLoss) {
        s_dropped++;
        return;
    }
    if (g_netCfg.simDelay > 0 || g_netCfg.simJitter > 0) {
        int i;
        for (i = 0; i < 256; i++)
            if (!s_delayed[i].used) {
                s_delayed[i].used = 1;
                s_delayed[i].at = now() + (DWORD)g_netCfg.simDelay +
                                  (DWORD)(g_netCfg.simJitter > 0 ? rand() % (g_netCfg.simJitter + 1) : 0);
                s_delayed[i].to = *to;
                s_delayed[i].size = size;
                memcpy(s_delayed[i].pkt, pkt, (size_t)size);
                return;
            }
    }
    sendto(s_sock, (const char *)pkt, size, 0, (const struct sockaddr *)to, sizeof(*to));
    s_sent++;
}

static void flushDelayed(void)
{
    DWORD t = now();
    int i;
    for (i = 0; i < 256; i++)
        if (s_delayed[i].used && (int)(t - s_delayed[i].at) >= 0) {
            s_delayed[i].used = 0;
            sendto(s_sock, (const char *)s_delayed[i].pkt, s_delayed[i].size, 0,
                   (const struct sockaddr *)&s_delayed[i].to, sizeof(s_delayed[i].to));
            s_sent++;
        }
}

/* ---- the event queue (the original's 0x1493534 pool; netPoolPopMsg 0x498860) ---- */

static NETEVT *queueEvent(int type, NETSESSION *s, intptr_t a, intptr_t b)
{
    NETEVT *e;
    if (s_evCount >= EVQ) {
        logErr("NET: the event queue is full, event %i dropped", type);
        return NULL;
    }
    e = &s_evq[(s_evHead + s_evCount) % EVQ];
    s_evCount++;
    e->type = type;
    e->s = s;
    e->a = a;
    e->b = b;
    e->size = 0;
    return e;
}

static void queueReceive(NETPLAYER *from, const unsigned char *data, int size)
{
    NETEVT *e;
    if (size < 0 || size > NET_MAX_PAYLOAD)
        return;
    e = queueEvent(NETEV_RECEIVE, &s_own, (intptr_t)from, (intptr_t)now());
    if (!e)
        return;
    e->size = size;
    if (size)
        memcpy(e->data, data, (size_t)size);
    s_recvd++;
}

/* ---- players ---- */

static NETPLAYER *playerById(int id)
{
    int i;
    for (i = 0; i < NET_MAX_PLAYERS; i++)
        if (s_own.players[i].used && s_own.players[i].id == id)
            return &s_own.players[i];
    return NULL;
}

static NETPLAYER *playerNew(int id, const char *name, const void *data, int size, int local)
{
    NETPLAYER *p = playerById(id);
    int i;
    if (!p)
        for (i = 0; i < NET_MAX_PLAYERS; i++)
            if (!s_own.players[i].used) {
                p = &s_own.players[i];
                break;
            }
    if (!p)
        return NULL;
    memset(p, 0, sizeof(*p));
    p->used = 1;
    p->id = id;
    p->local = local;
    lstrcpynA(p->name, name ? name : "", sizeof(p->name));
    if (size > 0 && size <= NET_MAX_DATA && data) {
        memcpy(p->data, data, (size_t)size);
        p->dataSize = size;
    }
    return p;
}

static int playerCount(void)
{
    int i, n = 0;
    for (i = 0; i < NET_MAX_PLAYERS; i++)
        n += s_own.players[i].used;
    return n;
}

/* ---- the reliable channel ---- */

static CONN *connOf(NETPLAYER *p)
{
    if (!s_isHost)
        return s_hostConn.used ? &s_hostConn : NULL;
    return p ? p->conn : NULL;
}

static void connReset(CONN *c, const struct sockaddr_in *addr)
{
    memset(c, 0, sizeof(*c));
    c->used = 1;
    c->addr = *addr;
    c->lastRecv = c->lastPing = now();
    c->rtt = 100.0f;
}

static void sendRel(CONN *c, int kind, const unsigned char *body, int size)
{
    PENDING *pd = NULL;
    int i, n;
    if (!c || !c->used || size < 0 || HDR + 3 + size > MAXPKT)
        return;
    for (i = 0; i < REL_WINDOW; i++)
        if (!c->pend[i].used) {
            pd = &c->pend[i];
            break;
        }
    if (!pd) {
        logErr("NET: %s: too many guaranteed messages in flight, one dropped", addrText(&c->addr));
        return;
    }
    n = header(pd->pkt, P_REL);
    put16(pd->pkt + n, c->sendSeq);
    pd->pkt[n + 2] = (unsigned char)kind;
    if (size)
        memcpy(pd->pkt + n + 3, body, (size_t)size);
    pd->size = n + 3 + size;
    pd->seq = c->sendSeq++;
    pd->used = 1;
    pd->first = pd->sent = now();
    rawSend(&c->addr, pd->pkt, pd->size);
}

static void sendUnrel(CONN *c, int kind, const unsigned char *body, int size)
{
    unsigned char pkt[MAXPKT];
    int n;
    if (!c || !c->used || size < 0 || HDR + 1 + size > MAXPKT)
        return;
    n = header(pkt, P_UNREL);
    pkt[n] = (unsigned char)kind;
    if (size)
        memcpy(pkt + n + 1, body, (size_t)size);
    rawSend(&c->addr, pkt, n + 1 + size);
}

static void sendKind(CONN *c, int reliable, int kind, const unsigned char *body, int size)
{
    if (reliable)
        sendRel(c, kind, body, size);
    else
        sendUnrel(c, kind, body, size);
}

static void resendPending(CONN *c)
{
    DWORD t = now();
    float rto = c->rtt * 1.5f + 30.0f;
    int i;
    if (rto < 100.0f)
        rto = 100.0f;
    for (i = 0; i < REL_WINDOW; i++) {
        PENDING *pd = &c->pend[i];
        if (pd->used && (float)(t - pd->sent) >= rto) {
            pd->sent = t;
            rawSend(&c->addr, pd->pkt, pd->size);
        }
    }
}

static void gotAck(CONN *c, unsigned seq)
{
    int i;
    for (i = 0; i < REL_WINDOW; i++)
        if (c->pend[i].used && c->pend[i].seq == (unsigned short)seq) {
            c->pend[i].used = 0;
            return;
        }
}

static void deliverKind(CONN *c, NETPLAYER *from, int kind, const unsigned char *body, int size, int reliable);

/* a reliable message: acknowledged; delivered in order (non-sequential game messages at once, never twice) */
static void gotRel(CONN *c, NETPLAYER *from, const unsigned char *b, int size)
{
    unsigned char ack[HDR + 2];
    unsigned seq;
    short d;
    int kind, ns;
    OOO *o;
    if (size < 3)
        return;
    seq = get16(b);
    kind = b[2];
    put16(ack + header(ack, P_ACK), seq);
    rawSend(&c->addr, ack, HDR + 2);
    d = (short)(unsigned short)(seq - c->recvNext);
    if (d < 0 || d >= REL_WINDOW)
        return;                                 /* a copy of one already delivered (or far out of the window) */
    ns = kind == K_GAME && size >= 6 && (b[5] & NETSEND_NONSEQ);
    o = &c->ooo[seq % REL_WINDOW];
    if (d > 0) {
        if (o->state && o->seq == (unsigned short)seq)
            return;
        o->seq = (unsigned short)seq;
        o->size = size - 3;
        memcpy(o->body, b + 3, (size_t)(size - 3));
        o->body[MAXPKT - 1] = (unsigned char)kind;
        o->state = 1;
        if (ns) {
            o->state = 2;
            deliverKind(c, from, kind, b + 3, size - 3, 1);
        }
        return;
    }
    if (!(o->state == 2 && o->seq == (unsigned short)seq))
        deliverKind(c, from, kind, b + 3, size - 3, 1);
    o->state = 0;
    c->recvNext++;
    for (;;) {                                  /* the ones kept for their turn */
        o = &c->ooo[c->recvNext % REL_WINDOW];
        if (!o->state || o->seq != c->recvNext)
            break;
        if (o->state == 1)
            deliverKind(c, from, o->body[MAXPKT - 1], o->body, o->size, 1);
        o->state = 0;
        c->recvNext++;
        if (!c->used)
            return;
    }
}

/* ---- the host's side ---- */

static void hostSendAll(int reliable, int kind, const unsigned char *body, int size, const NETPLAYER *except)
{
    int i;
    for (i = 0; i < NET_MAX_PLAYERS; i++) {
        NETPLAYER *p = &s_own.players[i];
        if (p->used && !p->local && p != except && p->conn)
            sendKind(p->conn, reliable, kind, body, size);
    }
}

static int joinBody(unsigned char *b, const NETPLAYER *p)
{
    int n = (int)strlen(p->name), k;
    b[0] = (unsigned char)p->id;
    b[1] = (unsigned char)n;
    memcpy(b + 2, p->name, (size_t)n);
    k = 2 + n;
    put16(b + k, (unsigned)p->dataSize);
    memcpy(b + k + 2, p->data, (size_t)p->dataSize);
    return k + 2 + p->dataSize;
}

/* a player is gone (host): its connection closed, the others told, the game event 5 */
static void hostRemove(NETPLAYER *p, int reason)
{
    unsigned char b[2];
    if (!p || !p->used || p->local)
        return;
    logMsg("NET: player %i (%s) left the session, reason %i", p->id, p->name, reason);
    b[0] = (unsigned char)p->id;
    b[1] = (unsigned char)reason;
    hostSendAll(1, K_PEER_LEAVE, b, 2, p);
    if (p->conn)
        p->conn->used = 0;
    p->conn = NULL;
    p->used = 0;                                /* (the slot keeps its data: the handle stays readable) */
    queueEvent(NETEV_PLAYER_DESTROY, &s_own, (intptr_t)p, reason);
}

/* modern (0.2.2, the user: "ha nem azonos verzión van a játékos nem engedi fel a szerverre"): RcCarsRe's version
 * (version.h) as {u8 len, text} after a HELLO's fingerprints and after a session answer's data - places the older
 * exes do not read, so the packets stay readable for them; a field that is missing reads as "" (0.2.1 or older) */
static int putVersion(unsigned char *p)
{
    int len = (int)strlen(RCRE_VERSION);
    p[0] = (unsigned char)len;
    memcpy(p + 1, RCRE_VERSION, (size_t)len);
    return 1 + len;
}

static void getVersion(const unsigned char *p, int room, char *out)
{
    int len = room > 0 ? p[0] : 0;
    out[0] = 0;
    if (len <= 0 || len >= NET_VERSION_LEN || 1 + len > room)
        return;
    memcpy(out, p + 1, (size_t)len);
    out[len] = 0;
    for (room = 0; room < len; room++)      /* (printable only: it is shown and logged) */
        if ((unsigned char)out[room] < 0x20 || (unsigned char)out[room] > 0x7e)
            out[room] = '?';
}

static void sendInfo(const struct sockaddr_in *to, unsigned echo)
{
    unsigned char pkt[MAXPKT];
    int n = header(pkt, P_INFO), len = (int)strlen(s_own.name);
    if (len > 0x7f)
        len = 0x7f;
    put32(pkt + n, echo);
    put32(pkt + n + 4, s_own.id);
    pkt[n + 8] = (unsigned char)playerCount();
    pkt[n + 9] = (unsigned char)s_own.maxPlayers;
    pkt[n + 10] = (unsigned char)len;
    memcpy(pkt + n + 11, s_own.name, (size_t)len);
    n += 11 + len;
    put16(pkt + n, (unsigned)s_own.dataSize);
    memcpy(pkt + n + 2, s_own.data, (size_t)s_own.dataSize);
    n += 2 + s_own.dataSize;
    n += putVersion(pkt + n);               /* (modern, 0.2.2: after the data; older clients read no further) */
    rawSend(to, pkt, n);
}

/* a refusal with its reason's text (shown by the client's join screen, older clients too) */
static void sendRefuse(const struct sockaddr_in *to, int reason, const char *text)
{
    unsigned char pkt[MAXPKT];
    int n = header(pkt, P_REFUSE), len = (int)strlen(text);
    if (len > 0x7e)
        len = 0x7e;
    pkt[n] = (unsigned char)reason;
    pkt[n + 1] = (unsigned char)len;
    memcpy(pkt + n + 2, text, (size_t)len);
    rawSend(to, pkt, n + 2 + len);
}

static void hostHello(const struct sockaddr_in *from, const unsigned char *b, int size)
{
    unsigned char pkt[MAXPKT], body[MAXPKT];
    NETPLAYER *p = NULL;
    int i, n, nameLen, dataSize, id;
    char name[0x20];
    if (size < 4 + 1 + 2)
        return;
    nameLen = b[4];
    if (nameLen > 0x1f || 5 + nameLen + 2 > size)
        return;
    memcpy(name, b + 5, (size_t)nameLen);
    name[nameLen] = 0;
    dataSize = (int)get16(b + 5 + nameLen);
    if (dataSize > NET_MAX_DATA || 7 + nameLen + dataSize > size)
        return;
    for (i = 0; i < NET_MAX_PLAYERS; i++)       /* a repeated HELLO: the same player */
        if (s_own.players[i].used && s_own.players[i].conn && sameAddr(&s_own.players[i].conn->addr, from))
            p = &s_own.players[i];
    if (!p) {
        unsigned cid = 0;
        char why[0x80], hw[65] = "", mac[65] = "", ip[0x20], ver[NET_VERSION_LEN] = "";
        if (7 + nameLen + dataSize + 68 <= size) {
            const unsigned char *x = b + 7 + nameLen + dataSize;
            cid = get32(x);
            bytesHex(x + 4, hw);
            bytesHex(x + 36, mac);
            getVersion(x + 68, size - (7 + nameLen + dataSize + 68), ver);
        }
        if (strcmp(ver, RCRE_VERSION)) {    /* (modern, 0.2.2: only the same version of the exe plays together) */
            _snprintf(why, sizeof(why) - 1, "Version mismatch: the server has RcCarsRe %s, you have %s",
                      RCRE_VERSION, ver[0] ? ver : "0.2.1 or older");
            why[sizeof(why) - 1] = 0;
            sendRefuse(from, REFUSE_VERSION, why);
            logMsg("NET: %s (%s) refused: RcCarsRe %s, this server %s", addrText(from), name,
                   ver[0] ? ver : "0.2.1 or older", RCRE_VERSION);
            return;
        }
        inet_ntop(AF_INET, (void *)&from->sin_addr, ip, sizeof(ip));
        if (s_admit && !s_admit(ip, cid, hw, mac, name, why, sizeof(why))) {
            int len = (int)strlen(why);
            n = header(pkt, P_REFUSE);
            pkt[n] = REFUSE_BANNED;
            pkt[n + 1] = (unsigned char)len;
            memcpy(pkt + n + 2, why, (size_t)len);
            rawSend(from, pkt, n + 2 + len);
            return;
        }
        if (playerCount() >= s_own.maxPlayers) {
            n = header(pkt, P_REFUSE);
            pkt[n] = REFUSE_FULL;
            rawSend(from, pkt, n + 1);
            logMsg("NET: %s refused: the session is full", addrText(from));
            return;
        }
        for (id = 2; id <= NET_MAX_PLAYERS && playerById(id); id++)
            ;
        if (id > NET_MAX_PLAYERS)
            return;
        for (i = 0; i < NET_MAX_PLAYERS && s_conns[i].used; i++)
            ;
        if (i == NET_MAX_PLAYERS)
            return;
        p = playerNew(id, name, b + 7 + nameLen, dataSize, 0);
        if (!p)
            return;
        connReset(&s_conns[i], from);
        p->conn = &s_conns[i];
        p->clientId = cid;
        lstrcpynA(p->hwid, hw, sizeof(p->hwid));
        lstrcpynA(p->macid, mac, sizeof(p->macid));
        logMsg("NET: player %i (%s) joined from %s", p->id, p->name, addrText(from));
        n = joinBody(body, p);                  /* the others learn of it; it learns of everybody */
        hostSendAll(1, K_PEER_JOIN, body, n, p);
        for (i = 0; i < NET_MAX_PLAYERS; i++)
            if (s_own.players[i].used && &s_own.players[i] != p) {
                n = joinBody(body, &s_own.players[i]);
                sendRel(p->conn, K_PEER_JOIN, body, n);
            }
        queueEvent(NETEV_PLAYER_CREATE, &s_own, (intptr_t)p, 0);
    }
    n = header(pkt, P_WELCOME);
    pkt[n] = (unsigned char)p->id;
    pkt[n + 1] = (unsigned char)s_own.maxPlayers;
    i = (int)strlen(s_own.name);
    pkt[n + 2] = (unsigned char)i;
    memcpy(pkt + n + 3, s_own.name, (size_t)i);
    n += 3 + i;
    put16(pkt + n, (unsigned)s_own.dataSize);
    memcpy(pkt + n + 2, s_own.data, (size_t)s_own.dataSize);
    rawSend(from, pkt, n + 2 + s_own.dataSize);
}

/* ---- delivery of a message kind (both sides) ---- */

static void deliverGame(NETPLAYER *from, const unsigned char *b, int size, int reliable)
{
    NETPLAYER *src;
    int to, n;
    if (size < 3)
        return;
    n = size - 3;
    if (n > NET_MAX_PAYLOAD)
        return;
    to = b[1];
    if (s_isHost) {                             /* modern (own UDP transport): the star's forwarding */
        src = from;
        if (!src || src->id != b[0])
            return;
        if (to == 0xff) {
            hostSendAll(reliable, K_GAME, b, size, src);
            queueReceive(src, b + 3, n);       /* (NL only keeps it from its own sender) */
        } else if (to == 1)
            queueReceive(src, b + 3, n);
        else {
            NETPLAYER *dst = playerById(to);
            if (dst && dst->conn)
                sendKind(dst->conn, reliable, K_GAME, b, size);
        }
        return;
    }
    src = playerById(b[0]);
    if (src)
        queueReceive(src, b + 3, n);
}

static void deliverKind(CONN *c, NETPLAYER *from, int kind, const unsigned char *b, int size, int reliable)
{
    NETPLAYER *p;
    int id, len, k;
    (void)c;
    switch (kind) {
    case K_GAME:
        deliverGame(from, b, size, reliable);
        break;
    case K_PEER_JOIN:                           /* client */
        if (s_isHost || size < 4)
            break;
        id = b[0];
        len = b[1];
        if (id < 1 || id > NET_MAX_PLAYERS || len > 0x1f || 2 + len + 2 > size)
            break;
        k = (int)get16(b + 2 + len);
        if (k > NET_MAX_DATA || 4 + len + k > size)
            break;
        {
            char name[0x20];
            memcpy(name, b + 2, (size_t)len);
            name[len] = 0;
            if (playerById(id))
                break;
            p = playerNew(id, name, b + 4 + len, k, 0);
            if (p)
                queueEvent(NETEV_PLAYER_CREATE, &s_own, (intptr_t)p, 0);
        }
        break;
    case K_PEER_LEAVE:                          /* client */
        if (s_isHost || size < 2)
            break;
        p = playerById(b[0]);
        if (p && !p->local) {
            p->used = 0;
            queueEvent(NETEV_PLAYER_DESTROY, &s_own, (intptr_t)p, b[1]);
        }
        break;
    case K_PEER_INFO:
        if (size < 3)
            break;
        k = (int)get16(b + 1);
        if (k > NET_MAX_DATA || 3 + k > size)
            break;
        p = s_isHost ? from : playerById(b[0]);
        if (!p || (s_isHost && p->id != b[0]) || p->local)
            break;
        memcpy(p->data, b + 3, (size_t)k);
        p->dataSize = k;
        if (s_isHost)
            hostSendAll(1, K_PEER_INFO, b, size, p);
        queueEvent(NETEV_PLAYER_INFO, &s_own, (intptr_t)p, 0);
        break;
    case K_SESSION_DATA:                        /* client */
        if (s_isHost || size < 3)
            break;
        k = (int)get16(b + 1);
        if (k > NET_MAX_DATA || 3 + k > size)
            break;
        s_own.maxPlayers = b[0];
        memcpy(s_own.data, b + 3, (size_t)k);
        s_own.dataSize = k;
        queueEvent(NETEV_SESSION, &s_own, 0, 0);
        break;
    case K_KICK:                                /* client: 'KILL' -> reason 4 */
    case K_BYE:
        if (s_isHost) {
            if (kind == K_BYE && from)
                hostRemove(from, NETR_NORMAL);
            break;
        }
        logMsg("NET: the session ended (%s)", kind == K_KICK ? "kicked" : "terminated by the host");
        s_own.used = 0;
        s_hostConn.used = 0;
        queueEvent(NETEV_TERMINATE, &s_own, 0, kind == K_KICK ? 4 : NETR_TERMINATED);
        break;
    case K_LATENCY:                             /* client: the host's latency of every player */
        if (s_isHost || size < 1 || 1 + b[0] * 3 > size)
            break;
        for (k = 0; k < b[0]; k++) {
            p = playerById(b[1 + k * 3]);
            if (p)
                p->hostLatency = get16(b + 2 + k * 3);
        }
        break;
    }
}

/* ---- the datagrams in ---- */

static NETPLAYER *hostPlayerAt(const struct sockaddr_in *a)
{
    int i;
    for (i = 0; i < NET_MAX_PLAYERS; i++)
        if (s_own.players[i].used && s_own.players[i].conn && sameAddr(&s_own.players[i].conn->addr, a))
            return &s_own.players[i];
    return NULL;
}

static void gotInfo(const struct sockaddr_in *from, const unsigned char *b, int size)
{
    NETSESSION *s = NULL, *freeSlot = NULL;
    unsigned id;
    int i, len, k;
    if (!s_enumOn || size < 11)
        return;
    id = get32(b + 4);
    len = b[10];
    if (len > 0x7f || 11 + len + 2 > size)
        return;
    k = (int)get16(b + 11 + len);
    if (k > NET_MAX_DATA || 13 + len + k > size)
        return;
    for (i = 0; i < NET_MAX_SESSIONS; i++) {
        if (s_enum[i].used && s_enum[i].id == id && sameAddr(&s_enum[i].addr, from))
            s = &s_enum[i];
        else if (!s_enum[i].used && !freeSlot)
            freeSlot = &s_enum[i];
    }
    if (!s) {
        if (!freeSlot)
            return;
        s = freeSlot;
        memset(s, 0, sizeof(*s));
        s->used = 1;
        s->id = id;
        s->addr = *from;
        logMsg("NET: session \"%.*s\" found at %s", len, (const char *)b + 11, addrText(from));
    }
    s->latency = now() - get32(b);
    s->nPlayers = b[8];
    s->maxPlayers = b[9];
    memcpy(s->name, b + 11, (size_t)len);
    s->name[len] = 0;
    memcpy(s->data, b + 13 + len, (size_t)k);
    s->dataSize = k;
    getVersion(b + 13 + len + k, size - (13 + len + k), s->version);
    s->lastSeen = now();
    queueEvent(NETEV_SESSION, s, 0, 0);
}

static void gotWelcome(const struct sockaddr_in *from, const unsigned char *b, int size)
{
    NETPLAYER *me;
    int len, k;
    if (s_isHost || !s_own.used || s_own.connectSt != NETCONN_PENDING || !sameAddr(from, &s_own.addr) || size < 5)
        return;
    len = b[2];
    if (len > 0x7f || 3 + len + 2 > size)
        return;
    k = (int)get16(b + 3 + len);
    if (k > NET_MAX_DATA || 5 + len + k > size || b[0] < 2 || b[0] > NET_MAX_PLAYERS)
        return;
    s_own.maxPlayers = b[1];
    memcpy(s_own.name, b + 3, (size_t)len);
    s_own.name[len] = 0;
    memcpy(s_own.data, b + 5 + len, (size_t)k);
    s_own.dataSize = k;
    s_own.connectSt = NETCONN_ESTABLISHED;
    connReset(&s_hostConn, from);
    me = playerNew(b[0], s_localName, s_localData, s_localDataSize, 1);
    logMsg("NET: connected to \"%s\" at %s as player %i", s_own.name, addrText(from), b[0]);
    queueEvent(NETEV_PLAYER_CREATE, &s_own, (intptr_t)me, 0);
    queueEvent(NETEV_CONNECT, &s_own, 0, 0);
}

static void gotPacket(const struct sockaddr_in *from, const unsigned char *pkt, int size, int discSock)
{
    const unsigned char *b = pkt + HDR;
    unsigned sess;
    int type, n = size - HDR;
    CONN *c = NULL;
    NETPLAYER *p = NULL;
    if (size < HDR || get32(pkt) != MAGIC || get16(pkt + 4) != PROTO_VERSION)
        return;
    sess = get32(pkt + 6);
    type = pkt[11];
    if (type == P_QUERY) {                      /* a host answers from its game socket */
        if (s_isHost && s_own.used && n >= 4)
            sendInfo(from, get32(b));
        return;
    }
    if (discSock)
        return;
    if (type == P_INFO) {
        gotInfo(from, b, n);
        return;
    }
    if (type == P_HELLO) {
        if (s_isHost && s_own.used && n >= 4 && (get32(b) == s_own.id || get32(b) == 0))
            hostHello(from, b, n);
        return;
    }
    if (type == P_WELCOME) {
        gotWelcome(from, b, n);
        return;
    }
    if (type == P_REFUSE) {
        if (!s_isHost && s_own.used && s_own.connectSt == NETCONN_PENDING && sameAddr(from, &s_own.addr)) {
            logMsg("NET: %s refused the connect (reason %i)", addrText(from), n > 0 ? b[0] : 0);
            s_refuseText[0] = 0;
            if (n >= 2 && b[1] < sizeof(s_refuseText) && 2 + b[1] <= n) {
                memcpy(s_refuseText, b + 2, b[1]);
                s_refuseText[b[1]] = 0;
                logMsg("NET: refused: %s", s_refuseText);
            }
            s_own.connectSt = NETCONN_REFUSED;
            queueEvent(NETEV_CONNECT, &s_own, 0, 0);
        }
        return;
    }
    if (!s_own.used || sess != s_own.id)
        return;
    if (s_isHost) {
        p = hostPlayerAt(from);
        c = p ? p->conn : NULL;
    } else if (s_hostConn.used && sameAddr(from, &s_hostConn.addr))
        c = &s_hostConn;
    if (!c)
        return;
    c->lastRecv = now();
    switch (type) {
    case P_REL:
        gotRel(c, p, b, n);
        break;
    case P_ACK:
        if (n >= 2)
            gotAck(c, get16(b));
        break;
    case P_UNREL:
        if (n >= 1)
            deliverKind(c, p, b[0], b + 1, n - 1, 0);
        break;
    case P_PING:
        if (n >= 4) {
            unsigned char pong[HDR + 4];
            put32(pong + header(pong, P_PONG), get32(b));
            rawSend(&c->addr, pong, HDR + 4);
        }
        break;
    case P_PONG:
        if (n >= 4) {
            float rtt = (float)(now() - get32(b));
            if (rtt >= 0.0f && rtt < 10000.0f) {
                c->rtt = c->haveRtt ? c->rtt * 0.8f + rtt * 0.2f : rtt;
                c->haveRtt = 1;
                if (s_isHost && p)
                    p->latency = (unsigned)(c->rtt * 0.5f);
            }
        }
        break;
    }
}

static void readSocket(SOCKET sk, int disc)
{
    unsigned char pkt[MAXPKT + 16];
    struct sockaddr_in from;
    SOCKLEN fromLen;
    int n, guard = 0;
    if (sk == INVALID_SOCKET)
        return;
    for (;;) {
        fromLen = sizeof(from);
        n = recvfrom(sk, (char *)pkt, sizeof(pkt), 0, (struct sockaddr *)&from, &fromLen);
        if (n == SOCKET_ERROR) {
            int e = WSAGetLastError();
            if (e == WSAEWOULDBLOCK || ++guard > 64)
                break;
            continue;                           /* (WSAECONNRESET after a send to a closed port: ignored) */
        }
        if (n > MAXPKT || fromLen != sizeof(from) || from.sin_family != AF_INET)
            continue;
        gotPacket(&from, pkt, n, disc);
    }
}

/* ---- sockets ---- */

static unsigned long bindAddress(void)
{
    struct in_addr a;
    if (g_netCfg.bindLoopback)
        return htonl(INADDR_LOOPBACK);
    if (g_netCfg.bindAddr[0] && inet_pton(AF_INET, g_netCfg.bindAddr, &a) == 1)
        return a.s_addr;
    return htonl(INADDR_ANY);
}

static SOCKET openSocket(int port, int reuse)
{
    struct sockaddr_in sa;
    u_long nb = 1;
    BOOL on = TRUE;
    SOCKET sk = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (sk == INVALID_SOCKET)
        return sk;
    if (reuse)
        setsockopt(sk, SOL_SOCKET, SO_REUSEADDR, (const char *)&on, sizeof(on));
    setsockopt(sk, SOL_SOCKET, SO_BROADCAST, (const char *)&on, sizeof(on));
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons((unsigned short)port);
    sa.sin_addr.s_addr = bindAddress();
    if (bind(sk, (struct sockaddr *)&sa, sizeof(sa)) == SOCKET_ERROR) {
        closesocket(sk);
        return INVALID_SOCKET;
    }
    ioctlsocket(sk, FIONBIO, &nb);
    {   /* (no WSAECONNRESET reports for datagrams to closed ports) */
        BOOL off = FALSE;
        DWORD ret = 0;
        WSAIoctl(sk, _WSAIOW(IOC_VENDOR, 12), &off, sizeof(off), NULL, 0, &ret, NULL, NULL);
    }
    return sk;
}

static int ensureSocket(void)
{
    struct sockaddr_in sa;
    SOCKLEN len = sizeof(sa);
    if (s_sock != INVALID_SOCKET)
        return 1;
    s_sock = openSocket(netGamePort(), 0);
    if (s_sock == INVALID_SOCKET) {
        logLevel(2, "NET: port %i is taken, the game socket takes a free one (hosting needs %i)\n", netGamePort(),
                 netGamePort());
        s_sock = openSocket(0, 0);
    }
    if (s_sock == INVALID_SOCKET) {
        logErr("NET: no UDP socket (error %i)", WSAGetLastError());
        return 0;
    }
    getsockname(s_sock, (struct sockaddr *)&sa, &len);
    s_sockPort = ntohs(sa.sin_port);
    logMsg("NET: game socket on %s:%i%s", g_netCfg.bindLoopback ? "127.0.0.1" : g_netCfg.bindAddr[0] ?
           g_netCfg.bindAddr : "any", s_sockPort, g_netCfg.bindLoopback ? " (loopback only)" : "");
    return 1;
}

/* ---- the system (0x4978c0 / 0x497bd0) ---- */

/* @ 0x4978c0  netSystemInit: Winsock and the local addresses for the "Machine IP address" text (up to 16, as the
 * original's gethostname / gethostbyname / inet_ntoa); modern (own UDP transport): no DirectPlay object, no
 * service provider list (the protocol is always "TCP/IP"; the transport is UDP) */
int netSystemInit(void)
{
    WSADATA wd;
    char host[256];
    struct addrinfo hints, *res = NULL, *ai;
    if (s_init)
        return 1;
    if (WSAStartup(MAKEWORD(2, 2), &wd) != 0) {
        logErr("NET: WSAStartup failed");
        return 0;
    }
    s_init = 1;
    keepAliveStart();                   /* (modern: the keep-alive thread) */
    s_nLocalAddr = 0;
    if (g_netCfg.bindLoopback)
        lstrcpyA(s_localAddr[s_nLocalAddr++], "127.0.0.1");
    else if (gethostname(host, sizeof(host)) == 0) {
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        hints.ai_flags = AI_NUMERICSERV;
        if (getaddrinfo(host, NULL, &hints, &res) == 0) {
            for (ai = res; ai && s_nLocalAddr < 16; ai = ai->ai_next)
                inet_ntop(AF_INET, &((struct sockaddr_in *)ai->ai_addr)->sin_addr, s_localAddr[s_nLocalAddr++],
                          0x40);
            freeaddrinfo(res);
        }
    }
    memset(&s_own, 0, sizeof(s_own));
    memset(s_enum, 0, sizeof(s_enum));
    s_evHead = s_evCount = 0;
    logMsg("NET: system up (own UDP transport, protocol %i, RcCarsRe %s: sessions of this version only), %i local "
           "address(es)%s%s", PROTO_VERSION, RCRE_VERSION, s_nLocalAddr, s_nLocalAddr ? ", first " : "",
           s_nLocalAddr ? s_localAddr[0] : "");
    if (g_netCfg.simLoss || g_netCfg.simDelay || g_netCfg.simJitter)
        logMsg("NET: simulator on: %i %% loss, %i ms delay, %i ms jitter", g_netCfg.simLoss, g_netCfg.simDelay,
               g_netCfg.simJitter);
    return 1;
}

/* @ 0x497bd0 */
void netSystemTerm(void)
{
    if (!s_init)
        return;
    keepAliveStop();
    if (s_own.used)
        netSessionEnd(&s_own);
    if (s_sock != INVALID_SOCKET)
        closesocket(s_sock);
    if (s_disc != INVALID_SOCKET)
        closesocket(s_disc);
    s_sock = s_disc = INVALID_SOCKET;
    WSACleanup();
    s_init = 0;
    logMsg("NET: system down (%i datagrams sent, %i messages received, %i dropped by the simulator)", s_sent, s_recvd,
           s_dropped);
}

/* @ 0x497c40 */
int netLocalAddrCount(void)
{
    return s_nLocalAddr;
}

/* @ 0x497c60 */
const char *netLocalAddr(int i)
{
    return i >= 0 && i < s_nLocalAddr ? s_localAddr[i] : "";
}

/* @ 0x492360 -> 0x498d90  the address object of the next enumeration / host: Network\serverName and portNum
 * (0: the default) */
int netSetAddress(const char *host, int port)
{
    lstrcpynA(s_serverName, host ? host : "", sizeof(s_serverName));
    s_serverPort = port;
    return 1;
}

/* ---- the frame (0x498840) and the queue (0x498860 / 0x498a00) ---- */

static void sendQueries(void)
{
    unsigned char pkt[HDR + 4];
    struct sockaddr_in to;
    int i, base = g_netCfg.port > 0 ? g_netCfg.port : 2302;
    header(pkt, P_QUERY);
    put32(pkt + 6, 0);
    put32(pkt + HDR, now());
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    if (s_serverName[0]) {                      /* a host typed in: queried by itself (unicast) */
        struct addrinfo hints, *res = NULL;
        memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_INET;
        hints.ai_socktype = SOCK_DGRAM;
        if (getaddrinfo(s_serverName, NULL, &hints, &res) == 0 && res) {
            to = *(struct sockaddr_in *)res->ai_addr;
            to.sin_port = htons((unsigned short)(s_serverPort > 0 ? s_serverPort : base));
            freeaddrinfo(res);
            rawSend(&to, pkt, HDR + 4);
        }
        return;
    }
    if (!g_netCfg.bindLoopback) {               /* "all available": the LAN */
        to.sin_addr.s_addr = htonl(INADDR_BROADCAST);
        to.sin_port = htons((unsigned short)g_netCfg.discoveryPort);
        rawSend(&to, pkt, HDR + 4);
    }
    netListPoll();                              /* modern (2027-01-02): and the games on the internet list */
    {
        unsigned long ip;
        int port;
        for (i = 0; netListGet(i, &ip, &port); i++) {
            to.sin_addr.s_addr = ip;
            to.sin_port = htons((unsigned short)port);
            rawSend(&to, pkt, HDR + 4);
        }
    }
    to.sin_addr.s_addr = htonl(INADDR_LOOPBACK); /* and the instances on this PC */
    for (i = 0; i < LOCAL_PORTS; i++) {
        to.sin_port = htons((unsigned short)(base + i));
        if (base + i != s_sockPort)
            rawSend(&to, pkt, HDR + 4);
    }
}

static void pingConn(CONN *c)
{
    unsigned char pkt[HDR + 4];
    if ((int)(now() - c->lastPing) < PING_EVERY)
        return;
    c->lastPing = now();
    put32(pkt + header(pkt, P_PING), now());
    rawSend(&c->addr, pkt, HDR + 4);
}

static void sendHello(void)
{
    unsigned char pkt[MAXPKT];
    int n = header(pkt, P_HELLO), len = (int)strlen(s_localName);
    put32(pkt + n, s_own.id);
    pkt[n + 4] = (unsigned char)len;
    memcpy(pkt + n + 5, s_localName, (size_t)len);
    n += 5 + len;
    put16(pkt + n, (unsigned)s_localDataSize);
    memcpy(pkt + n + 2, s_localData, (size_t)s_localDataSize);
    n += 2 + s_localDataSize;           /* modern (server features): the client id and the two SHA-256 hardware
                                         * fingerprints (32 bytes each, never the raw values) */
    put32(pkt + n, g_netCfg.clientId);
    hexBytes(g_netCfg.hwid, pkt + n + 4);
    hexBytes(g_netCfg.macid, pkt + n + 36);
    n += 68;
    n += putVersion(pkt + n);               /* (modern, 0.2.2: the host refuses another version) */
    rawSend(&s_own.addr, pkt, n);
}

/* modern (2026-11-20, the testers: "Connection Lost" after the synchronization, on every host, with UPnP or Radmin):
 * a long piece of work on the main thread left the transport unserved - the texture depth companions of a level's
 * first frames took 16 s of CPU on a tester's PC (texdepth.c, called from the texture uploads, drv.c) - and the peer,
 * hearing nothing for CONN_TIMEOUT, dropped us. Such work calls this: the peers are pinged (pingConn: once a second
 * each; any datagram resets their timeout). Nothing is read here: what arrives waits in the socket for the next
 * frame's netPoolUpdate, so no event is queued, dropped or reordered, and our own timeouts are judged then, after
 * the waiting datagrams are read. (The original's DirectPlay kept its connections from threads of its own.) */
static void pingAll(void)
{
    int i;
    if (s_isHost) {
        for (i = 0; i < NET_MAX_PLAYERS; i++) {
            NETPLAYER *p = &s_own.players[i];
            if (p->used && !p->local && p->conn)
                pingConn(p->conn);
        }
    } else if (s_hostConn.used && s_own.connectSt != NETCONN_PENDING)
        pingConn(&s_hostConn);
}

/* modern (2026-12-10, Aeralise: "Connection Lost" before the start on the PS2 port's Carib, whoever hosts; its
 * first frames with realtime shadows and reflections at 2560 x 1440 held the main thread longer than CONN_TIMEOUT
 * somewhere netKeepAlive is not called): a thread pings the peers whenever the main thread has not served the
 * transport for KEEPALIVE_IDLE ms, whatever holds it. It only sends pings (each connection's own, PING_EVERY apart)
 * under s_lock, the transport's lock, which netPoolUpdate and netKeepAlive hold too; nothing is read or queued
 * there. The connections are static (s_conns, s_hostConn), so a ping never touches freed memory. */
#define KEEPALIVE_IDLE 1000
static void *s_lock, *s_watch;
static volatile LONG s_watchStop;
static volatile DWORD s_served, s_busyFrom, s_busyMax;
static volatile LONG s_busyPings;

static unsigned keepAliveThread(void *arg)
{
    (void)arg;
    while (!s_watchStop) {
        platSleep(200);
        platMutexLock(s_lock);
        if (s_init && s_own.used && (int)(now() - s_served) > KEEPALIVE_IDLE) {
            if (!s_busyPings)
                s_busyFrom = s_served;
            s_busyPings++;
            pingAll();
        }
        platMutexUnlock(s_lock);
    }
    return 0;
}

/* the main thread served the transport (s_lock held): a stall the thread bridged is logged here, not there */
static void served(void)
{
    s_served = now();
    if (s_busyPings) {
        DWORD ms = s_served - s_busyFrom;
        logMsg("NET: the main thread was busy for %u ms; the connections were kept alive from a thread", (unsigned)ms);
        s_busyPings = 0;
    }
}

static void keepAliveStart(void)
{
    if (!s_lock)
        s_lock = platMutexCreate();
    s_served = now();
    s_watchStop = 0;
    if (!s_watch && s_lock)
        s_watch = platThreadCreate(keepAliveThread, NULL);
}

static void keepAliveStop(void)
{
    if (s_watch) {
        s_watchStop = 1;
        platThreadJoin(s_watch);
        s_watch = NULL;
    }
}

void netKeepAlive(void)
{
    static DWORD last;
    DWORD t;
    if (!s_init || !s_own.used)
        return;
    t = now();
    if ((int)(t - last) < 100)
        return;
    last = t;
    if (s_lock)
        platMutexLock(s_lock);
    served();
    pingAll();
    if (s_lock)
        platMutexUnlock(s_lock);
}

static void poolUpdate(void);

/* @ 0x498840  the transport's frame: the datagrams in (the original's DirectPlay threads), the resends, the pings,
 * the timeouts, the enumeration's queries, a connect's HELLOs */
void netPoolUpdate(void)
{
    if (!s_init)
        return;
    if (s_lock)
        platMutexLock(s_lock);
    served();
    poolUpdate();
    if (s_lock)
        platMutexUnlock(s_lock);
}

static void poolUpdate(void)
{
    DWORD t = now();
    int i;
    readSocket(s_sock, 0);
    readSocket(s_disc, 1);
    flushDelayed();
    if (s_enumOn && (int)(t - s_lastQuery) >= QUERY_EVERY) {
        s_lastQuery = t;
        sendQueries();
    }
    if (!s_own.used)
        return;
    if (!s_isHost && s_own.connectSt == NETCONN_PENDING) {
        if ((int)(t - s_connectStart) >= CONNECT_TIMEOUT) {
            logMsg("NET: the connect to %s timed out", addrText(&s_own.addr));
            s_own.connectSt = NETCONN_ERROR;
            queueEvent(NETEV_CONNECT, &s_own, 0, 0);
        } else if ((int)(t - s_lastHello) >= HELLO_EVERY) {
            s_lastHello = t;
            sendHello();
        }
        return;
    }
    if (s_isHost) {
        for (i = 0; i < NET_MAX_PLAYERS; i++) {
            NETPLAYER *p = &s_own.players[i];
            if (!p->used || p->local || !p->conn)
                continue;
            resendPending(p->conn);
            pingConn(p->conn);
            if ((int)(t - p->conn->lastRecv) > CONN_TIMEOUT)
                hostRemove(p, NETR_LOST);
        }
        if ((int)(t - s_lastLatency) >= PING_EVERY) {   /* the players' latencies for the clients */
            unsigned char b[1 + NET_MAX_PLAYERS * 3];
            int n = 0;
            s_lastLatency = t;
            for (i = 0; i < NET_MAX_PLAYERS; i++)
                if (s_own.players[i].used) {
                    b[1 + n * 3] = (unsigned char)s_own.players[i].id;
                    put16(b + 2 + n * 3, s_own.players[i].latency);
                    n++;
                }
            b[0] = (unsigned char)n;
            hostSendAll(0, K_LATENCY, b, 1 + n * 3, NULL);
        }
    } else if (s_hostConn.used) {
        resendPending(&s_hostConn);
        pingConn(&s_hostConn);
        for (i = 0; i < NET_MAX_PLAYERS; i++) {         /* the latency of each player as seen from here */
            NETPLAYER *p = &s_own.players[i];
            unsigned me = (unsigned)(s_hostConn.rtt * 0.5f);
            if (p->used)
                p->latency = p->local ? 0 : p->id == 1 ? me : p->hostLatency + me;
        }
        if ((int)(t - s_hostConn.lastRecv) > CONN_TIMEOUT) {
            logMsg("NET: the connection to the host was lost");
            s_own.used = 0;
            s_hostConn.used = 0;
            queueEvent(NETEV_TERMINATE, &s_own, 0, NETR_LOST);
        }
    }
}

/* @ 0x498860 + 0x498a00 (netPoolPopMsg)  the next event; a receive's data becomes the session's receive buffer
 * (0x499330 copies it there) */
int netPoolPopMsg(int *type, NETSESSION **s, intptr_t *a, intptr_t *b)
{
    NETEVT *e;
    if (!s_evCount)
        return 0;
    e = &s_evq[s_evHead];
    s_evHead = (s_evHead + 1) % EVQ;
    s_evCount--;
    *type = e->type;
    *s = e->s;
    *a = e->a;
    *b = e->b;
    if (e->type == NETEV_RECEIVE && e->s) {
        e->s->recvSize = e->size;
        memcpy(e->s->recv, e->data, (size_t)e->size);
    }
    return 1;
}

/* ---- sessions ---- */

/* @ 0x4994e0  netSessionStart: host a session (netHostCreate): maxPlayers (at least 2), the name, the application
 * data; the host's own player is created (game event 4). Modern: the game socket must have the game port. */
int netSessionStart(int maxPlayers, const char *name, const void *data, int size)
{
    if (!s_init || maxPlayers < 2 || size > NET_MAX_DATA || !ensureSocket())
        return 0;
    if (s_sockPort != netGamePort()) {
        logErr("NET: cannot host: port %i is in use", netGamePort());
        return 0;
    }
    if (maxPlayers > 6)                         /* (the game's records hold 6 players, 0x149e044) */
        maxPlayers = 6;
    memset(&s_own, 0, sizeof(s_own));
    memset(s_conns, 0, sizeof(s_conns));
    s_own.used = 1;
    s_own.own = 1;
    s_own.id = ((unsigned)rand() << 16) ^ (unsigned)rand() ^ now();
    if (!s_own.id)
        s_own.id = 1;
    lstrcpynA(s_own.name, name ? name : "", sizeof(s_own.name));
    s_own.maxPlayers = maxPlayers;
    if (size > 0 && data)
        memcpy(s_own.data, data, (size_t)size);
    s_own.dataSize = size > 0 ? size : 0;
    s_own.connectSt = NETCONN_ESTABLISHED;
    s_isHost = 1;
    if (s_disc == INVALID_SOCKET) {
        s_disc = openSocket(g_netCfg.discoveryPort, 1);
        if (s_disc == INVALID_SOCKET)
            logLevel(2, "NET: the discovery port %i is not available (the LAN list will not see this host; direct "
                     "joins work)\n", g_netCfg.discoveryPort);
    }
    {
        NETPLAYER *me = playerNew(1, s_localName, s_localData, s_localDataSize, 1);
        queueEvent(NETEV_PLAYER_CREATE, &s_own, (intptr_t)me, 0);
    }
    logMsg("NET: hosting \"%s\" (max %i players) on port %i, session %08x", s_own.name, maxPlayers, s_sockPort,
           s_own.id);
    return 1;
}

/* @ 0x497240  netEnumSessionsBegin: queries until cancelled (the original's EnumHosts with count -1); the server
 * name of netSetAddress (empty: the LAN and this PC) */
int netEnumSessionsBegin(int retry)
{
    (void)retry;
    if (!s_init || !ensureSocket())
        return 0;
    memset(s_enum, 0, sizeof(s_enum));
    s_enumOn = 1;
    s_lastQuery = now() - QUERY_EVERY;
    logMsg("NET: searching for sessions%s%s", s_serverName[0] ? " at " : " on the LAN and this PC",
           s_serverName[0] ? s_serverName : "");
    return 1;
}

/* @ 0x4973b0  netEnumSessionsCancel */
void netEnumSessionsCancel(void)
{
    s_enumOn = 0;
}

/* @ 0x4996d0  netSessionConnectBegin (0x492240): connect to an enumerated session, async; game event 2 when it is
 * done. The player's name and data are those netPlayerSetData set before. */
int netSessionConnectBegin(NETSESSION *s)
{
    int i;
    if (!s_init || !s || !ensureSocket())
        return 0;
    for (i = 0; i < NET_MAX_SESSIONS && s != &s_enum[i]; i++)
        ;
    if (i == NET_MAX_SESSIONS || !s->used)
        return 0;
    if (strcmp(s->version, RCRE_VERSION)) {
        /* (modern, 0.2.2) a host of another version: refused here, as that host would (one of 0.2.1 or older does
         * not check: it would let us in) - the join screen shows the reason as a host's refusal */
        _snprintf(s_refuseText, sizeof(s_refuseText) - 1, "Version mismatch: the server has RcCarsRe %s, you have %s",
                  s->version[0] ? s->version : "0.2.1 or older", RCRE_VERSION);
        s_refuseText[sizeof(s_refuseText) - 1] = 0;
        logMsg("NET: \"%s\" at %s not joined: %s", s->name, addrText(&s->addr), s_refuseText);
        s_enumOn = 0;
        memset(&s_own, 0, sizeof(s_own));
        s_own.used = 1;
        s_own.addr = s->addr;
        s_own.connectSt = NETCONN_REFUSED;
        s_isHost = 0;
        queueEvent(NETEV_CONNECT, &s_own, 0, 0);
        return 1;
    }
    s_enumOn = 0;
    memset(&s_own, 0, sizeof(s_own));
    s_own.used = 1;
    s_own.own = 1;
    s_own.id = s->id;
    lstrcpynA(s_own.name, s->name, sizeof(s_own.name));
    s_own.maxPlayers = s->maxPlayers;
    s_own.addr = s->addr;
    s_own.connectSt = NETCONN_PENDING;
    s_isHost = 0;
    s_connectStart = now();
    s_lastHello = now() - HELLO_EVERY;
    memset(&s_hostConn, 0, sizeof(s_hostConn));
    logMsg("NET: connecting to \"%s\" at %s", s_own.name, addrText(&s_own.addr));
    return 1;
}

/* @ 0x499870  netSessionConnectCancel */
void netSessionConnectCancel(NETSESSION *s)
{
    if (s == &s_own && s_own.used && !s_isHost && s_own.connectSt == NETCONN_PENDING) {
        logMsg("NET: connect cancelled");
        s_own.used = 0;
    }
}

/* @ 0x499900  netSessionEnd: the host terminates the session (every client: game event 3, reason 2); a client
 * leaves it (the others: event 5, reason 4) */
void netSessionEnd(NETSESSION *s)
{
    unsigned char b = NETR_NORMAL;
    int k;
    if (s != &s_own || !s_own.used)
        return;
    logMsg("NET: session \"%s\" ended (%s)", s_own.name, s_isHost ? "host" : "left");
    for (k = 0; k < 3; k++) {                   /* (sent unreliably three times and once reliably: the last word) */
        if (s_isHost)
            hostSendAll(0, K_BYE, &b, 1, NULL);
        else if (s_hostConn.used)
            sendUnrel(&s_hostConn, K_BYE, &b, 1);
    }
    if (s_isHost)
        hostSendAll(1, K_BYE, &b, 1, NULL);
    else if (s_hostConn.used)
        sendRel(&s_hostConn, K_BYE, &b, 1);
    flushDelayed();
    s_own.used = 0;
    s_hostConn.used = 0;
    memset(s_conns, 0, sizeof(s_conns));
    if (s_disc != INVALID_SOCKET) {
        closesocket(s_disc);
        s_disc = INVALID_SOCKET;
    }
    s_isHost = 0;
}

/* @ 0x4994b0 */
NETSESSION *netSessionGetActive(void)
{
    return s_own.used && (s_isHost || s_own.connectSt == NETCONN_ESTABLISHED) ? &s_own : NULL;
}

int netSessionIsHost(void)
{
    return s_own.used && s_isHost;
}

unsigned netSessionId(void)
{
    return s_own.used ? s_own.id : 0;
}

/* rebuild only (the Discord join secret of a client): the joined host's "address:port" */
int netSessionHostAddress(char *out, int size)
{
    char ip[64];
    if (!s_own.used || s_isHost || s_own.connectSt != NETCONN_ESTABLISHED || !s_own.addr.sin_port)
        return 0;
    inet_ntop(AF_INET, (void *)&s_own.addr.sin_addr, ip, sizeof(ip));
    _snprintf(out, (size_t)size, "%s:%u", ip, (unsigned)ntohs(s_own.addr.sin_port));
    out[size - 1] = 0;
    return 1;
}

static int sessionValid(const NETSESSION *s)
{
    int i;
    if (s == &s_own)
        return 1;
    for (i = 0; i < NET_MAX_SESSIONS; i++)
        if (s == &s_enum[i])
            return s->used;
    return 0;
}

/* @ 0x499a30 */
int netSessionGetConnectSt(NETSESSION *s)
{
    return s && sessionValid(s) ? s->connectSt : NETCONN_ERROR;
}

/* @ 0x499aa0  the enumeration's round trip */
unsigned netSessionGetLatencyMS(NETSESSION *s)
{
    return s && sessionValid(s) ? s->latency : 0;
}

/* @ 0x499af0 */
int netSessionGetNCurPlayers(NETSESSION *s)
{
    if (!s || !sessionValid(s))
        return 0;
    return s == &s_own ? playerCount() : s->nPlayers;
}

/* @ 0x499b50 */
int netSessionGetNMaxPlayers(NETSESSION *s)
{
    return s && sessionValid(s) ? s->maxPlayers : 0;
}

/* @ 0x499bb0 */
const char *netSessionGetName(NETSESSION *s)
{
    return s && sessionValid(s) ? s->name : "";
}

/* modern (0.2.2): an enumerated host's RcCarsRe version ("" 0.2.1 or older) and whether it is ours */
const char *netSessionGetVersion(NETSESSION *s)
{
    return s && sessionValid(s) ? s->version : "";
}

int netSessionVersionOk(NETSESSION *s)
{
    return !strcmp(netSessionGetVersion(s), RCRE_VERSION);
}

/* @ 0x499c30 */
int netSessionGetDataSize(NETSESSION *s)
{
    return s && sessionValid(s) ? s->dataSize : 0;
}

/* @ 0x499c90 */
void *netSessionGetDataPointer(NETSESSION *s, int size)
{
    if (!s || !sessionValid(s) || size != s->dataSize)
        return NULL;
    return s->data;
}

/* @ 0x499cf0  netSessionSetData: the host's application data (SetApplicationDesc); every client gets game event 1
 * for its session (the host too, as DirectPlay's APPLICATION_DESC) */
int netSessionSetData(NETSESSION *s, const void *data, int size)
{
    unsigned char b[3 + NET_MAX_DATA];
    if (s != &s_own || !s_own.used || !s_isHost || size < 0 || size > NET_MAX_DATA)
        return 0;
    if (size && data)
        memcpy(s_own.data, data, (size_t)size);
    s_own.dataSize = size;
    b[0] = (unsigned char)s_own.maxPlayers;
    put16(b + 1, (unsigned)size);
    memcpy(b + 3, s_own.data, (size_t)size);
    hostSendAll(1, K_SESSION_DATA, b, 3 + size, NULL);
    queueEvent(NETEV_SESSION, &s_own, 0, 0);
    return 1;
}

/* @ 0x499e20 */
NETPLAYER *netSessionGetPlayerLocal(NETSESSION *s)
{
    int i;
    if (s != &s_own)
        return NULL;
    for (i = 0; i < NET_MAX_PLAYERS; i++)
        if (s_own.players[i].used && s_own.players[i].local)
            return &s_own.players[i];
    return NULL;
}

/* @ 0x499e70 */
int netSessionGetRecieveDataSize(NETSESSION *s)
{
    return s == &s_own ? s_own.recvSize : 0;
}

/* @ 0x499ec0 */
void *netSessionGetRecieveDataPointer(NETSESSION *s)
{
    return s == &s_own ? s_own.recv : NULL;
}

/* ---- players ---- */

/* @ 0x4985f0 (netPlayerCheck): a player of the own session (a departed one still reads, as the slot's data stays) */
int netPlayerIsValid(const NETPLAYER *p)
{
    return p && p >= s_own.players && p < s_own.players + NET_MAX_PLAYERS;
}

int netPlayerId(const NETPLAYER *p)
{
    return netPlayerIsValid(p) ? p->id : 0;
}

/* @ 0x497f80  netPlayerSetData (SetPeerInfo, flags 1 name | 2 data): the own player's peer info data; everybody
 * gets game event 6 (the own side too). The name is the data's 'NAME' entry. */
int netPlayerSetData(NETPLAYER *p, const void *data, int size, int unused, int flags)
{
    unsigned char b[3 + NET_MAX_DATA];
    NETPLAYER *me;
    NETTLV *t;
    (void)unused;
    (void)flags;
    (void)p;
    if (size < 0 || size > NET_MAX_DATA)
        return 0;
    if (size && data)
        memcpy(s_localData, data, (size_t)size);
    s_localDataSize = size;
    s_localName[0] = 0;
    {
        unsigned char tmp[NET_MAX_DATA];
        memcpy(tmp, s_localData, (size_t)size);
        if ((t = netTlvAttach(tmp, size)) != NULL) {
            char name[0x10];
            unsigned got = 0;
            if (netTlvGet(t, 0x4e414d45, name, sizeof(name) - 1, &got)) {  /* 'NAME' */
                name[got < sizeof(name) ? got : sizeof(name) - 1] = 0;
                lstrcpynA(s_localName, name, sizeof(s_localName));
            }
        }
    }
    me = netSessionGetActive() ? netSessionGetPlayerLocal(&s_own) : NULL;
    if (!me)
        return 1;
    memcpy(me->data, s_localData, (size_t)size);
    me->dataSize = size;
    b[0] = (unsigned char)me->id;
    put16(b + 1, (unsigned)size);
    memcpy(b + 3, s_localData, (size_t)size);
    if (s_isHost)
        hostSendAll(1, K_PEER_INFO, b, 3 + size, NULL);
    else
        sendRel(&s_hostConn, K_PEER_INFO, b, 3 + size);
    queueEvent(NETEV_PLAYER_INFO, &s_own, (intptr_t)me, 0);
    return 1;
}

/* @ 0x4981e0 */
int netPlayerGetDataSize(NETPLAYER *p)
{
    return netPlayerIsValid(p) ? p->dataSize : 0;
}

/* @ 0x498230 */
void *netPlayerGetDataPointer(NETPLAYER *p, int size)
{
    if (!netPlayerIsValid(p) || size != p->dataSize)
        return NULL;
    return p->data;
}

/* @ 0x4982b0  netPlayerKill (DestroyPeer with "KILL"): the host drops the player; it gets game event 3 (reason 4),
 * the others event 5 (reason 1) */
int netPlayerKill(NETPLAYER *p)
{
    int k;
    if (!s_isHost || !netPlayerIsValid(p) || !p->used || p->local || !p->conn)
        return 0;
    for (k = 0; k < 3; k++)
        sendUnrel(p->conn, K_KICK, NULL, 0);
    hostRemove(p, NETR_HOSTKILLED);
    return 1;
}

/* @ 0x498330 */
unsigned netPlayerGetLatency(NETPLAYER *p)
{
    return netPlayerIsValid(p) ? p->latency : 0;
}

/* @ 0x4986d0  netPlayerSendTo: to a player or NET_TO_ALL; guaranteed / non-sequential / no loop-back; at most 0x400
 * bytes. The timeout (0: the original's 3000 ms) only matters for DirectPlay's own queue: modern (own UDP
 * transport) - a guaranteed message is resent until it arrives or the connection is lost. */
int netPlayerSendTo(NETPLAYER *to, const void *data, int size, unsigned flags, unsigned timeoutMs)
{
    unsigned char b[3 + NET_MAX_PAYLOAD];
    NETPLAYER *me;
    int rel = (flags & NETSEND_GUARANTEED) != 0;
    (void)timeoutMs;
    if (!netSessionGetActive() || size < 0 || size > NET_MAX_PAYLOAD || (size && !data))
        return 0;
    me = netSessionGetPlayerLocal(&s_own);
    if (!me)
        return 0;
    if (to != NET_TO_ALL && (!netPlayerIsValid(to) || !to->used))
        return 0;
    if (to == me) {                             /* the own player: delivered locally */
        queueReceive(me, (const unsigned char *)data, size);
        return 1;
    }
    b[0] = (unsigned char)me->id;
    b[1] = (unsigned char)(to == NET_TO_ALL ? 0xff : to->id);
    b[2] = (unsigned char)flags;
    if (size)
        memcpy(b + 3, data, (size_t)size);
    if (s_isHost) {
        if (to == NET_TO_ALL)
            hostSendAll(rel, K_GAME, b, 3 + size, NULL);
        else if (to->conn)
            sendKind(to->conn, rel, K_GAME, b, 3 + size);
    } else
        sendKind(&s_hostConn, rel, K_GAME, b, 3 + size);
    if (to == NET_TO_ALL && !(flags & NETSEND_NOLOOPBACK))
        queueReceive(me, (const unsigned char *)data, size);
    return 1;
}

/* @ 0x498280 */
int netPlayerSend(NETPLAYER *to, const void *data, int size, unsigned flags, unsigned timeoutMs)
{
    return netPlayerSendTo(to, data, size, flags, timeoutMs);
}

/* ---- modern (server features) ---- */

int netPlayerAddress(const NETPLAYER *p, char *out, int size)
{
    if (!netPlayerIsValid(p) || !p->conn) {
        lstrcpynA(out, "local", size);
        return 0;
    }
    inet_ntop(AF_INET, (void *)&p->conn->addr.sin_addr, out, (size_t)size);
    return 1;
}

unsigned netPlayerClientId(const NETPLAYER *p)
{
    if (!netPlayerIsValid(p))
        return 0;
    return p->local ? g_netCfg.clientId : p->clientId;
}

void netPlayerHwid(const NETPLAYER *p, char *hwid, char *macid)
{
    hwid[0] = macid[0] = 0;
    if (!netPlayerIsValid(p))
        return;
    lstrcpynA(hwid, p->local ? g_netCfg.hwid : p->hwid, 65);
    lstrcpynA(macid, p->local ? g_netCfg.macid : p->macid, 65);
}

void netSetAdmit(NETADMITCB cb)
{
    s_admit = cb;
}

const char *netRefuseText(void)
{
    return s_refuseText;
}
