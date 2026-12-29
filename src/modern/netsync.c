/* The network game's added sync (modern, not in the original game; 2026-12-04, the user: "every animation synced in
 * multiplayer, and every animal and object hit too"). The original syncs People, Dog, Guard, Stone, the Btr's tower
 * and the Crab's appearance (src\net\netobj.c, GSRV); each machine ran its own Seagull and Spider (and with them the
 * extension mod's PS2 frogs, hens, pigs and bugs, which are Spiders), and the rebuild's own additions - the UFOs,
 * the periscopes, the storm's lightning - were each machine's too. Here the host's are sent and the clients follow.
 *
 * It is on in a session whose host says so: the session TLV's 'SYNC' = 1 (gmnet.c; an original or older host sends
 * none, and then every machine runs its own as before). One table message, net id 0x21 (GNET 0x407); the first byte
 * is the kind:
 *   1 STATE  host -> all     parts {u32 class, u16 number, u8 length, data}, not guaranteed (a frame's bundle)
 *   2 EVENT  host -> all     the same parts, guaranteed
 *   3 HIT    client -> host  {u32 class, u16 number}: the sender's own car hit that object
 * A client takes 1 / 2 only from the host (wire id 1). The parts' classes:
 *   'SPDR', 'GULL'   the instance's netAnim part (netobj.c: its place, orientation and sequence, 10 a second while
 *                    it is shown), passed to the instance as gmp 0x25b
 *   'PERI'           a periscope's state (periscope.c), the number is the Stone's
 *   'UFO$'           a UFO's state (ufo.c), the number is its index
 *   'LGHT'           a lightning strike (weather.c)
 * HIT: 'SPDR' squashes the spider on the host (gmp 0x4e21 to the instance), 'PERI' sinks the periscope.
 * An original or older client ignores the message (no handler for the net id) and runs its own. */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "net.h"
#include "gmnet.h"
#include "players.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "periscope.h"
#include "ufo.h"
#include "weather.h"
#include "netsync.h"

#define NS_NETID    0x21
#define NS_MAX      1000
enum { NS_STATE = 1, NS_EVENT, NS_HIT };

static unsigned char s_state[NS_MAX + 1], s_event[NS_MAX + 1];
static int s_nState, s_nEvent;      /* the bytes after the kind */
static unsigned s_sent, s_got, s_hits;
static int s_logged;

int netSyncOn(void)
{
    int m = gsGetMode();
    return (m == 7 || m == 8) && gmRaceNetGetSync();
}

int netSyncHost(void)
{
    return gsGetMode() == 7 && gmRaceNetGetSync();
}

int netSyncClient(void)
{
    return gsGetMode() == 8 && gmRaceNetGetSync();
}

static void flush(unsigned char *buf, int *n, int kind)
{
    if (*n < 1)
        return;
    buf[0] = (unsigned char)kind;
    if (kind == NS_EVENT)
        gmNetSend0(NET_TO_ALL, NS_NETID, buf, *n + 1, NETSEND_GUARANTEED | NETSEND_NOLOOPBACK);
    else
        gmNetSend(NET_TO_ALL, NS_NETID, buf, *n + 1, NETSEND_NONSEQ | NETSEND_NOLOOPBACK, 2000);
    s_sent += (unsigned)*n + 1;
    *n = 0;
}

static void add(unsigned char *buf, int *n, int kind, unsigned cls, int nmb, const void *data, int len)
{
    unsigned char *p;
    unsigned short k = (unsigned short)nmb;
    if (!netSyncHost() || len < 0 || len > 255)
        return;
    if (*n + 7 + len > NS_MAX)
        flush(buf, n, kind);
    p = buf + 1 + *n;
    memcpy(p, &cls, 4);
    memcpy(p + 4, &k, 2);
    p[6] = (unsigned char)len;
    if (len)
        memcpy(p + 7, data, (size_t)len);
    *n += 7 + len;
}

void netSyncState(unsigned cls, int nmb, const void *data, int len)
{
    add(s_state, &s_nState, NS_STATE, cls, nmb, data, len);
}

void netSyncEvent(unsigned cls, int nmb, const void *data, int len)
{
    add(s_event, &s_nEvent, NS_EVENT, cls, nmb, data, len);
}

/* a client: its own car hit the object; the host decides what comes of it */
void netSyncHit(unsigned cls, int nmb)
{
    unsigned char b[7];
    unsigned short k = (unsigned short)nmb;
    int i, n;
    if (!netSyncClient())
        return;
    b[0] = NS_HIT;
    memcpy(b + 1, &cls, 4);
    memcpy(b + 5, &k, 2);
    n = gmRaceNetCount();
    for (i = 0; i < n; i++)             /* the record whose player has the wire id 1 */
        if (netPlayerId(gmRaceNetPlayer(i)) == 1)
            gmNetSend0(gmRaceNetPlayer(i), NS_NETID, b, sizeof(b), NETSEND_GUARANTEED);
    s_hits++;
}

/* race.c, each frame of a network race: the frame's parts out */
void netSyncFrame(void)
{
    if (!netSyncHost()) {
        s_nState = s_nEvent = 0;
        return;
    }
    flush(s_event, &s_nEvent, NS_EVENT);
    flush(s_state, &s_nState, NS_STATE);
    if (!s_logged && s_sent) {
        s_logged = 1;
        logMsg("NETSYNC: the host sends the added sync (seagulls, spiders and the mod's animals, periscopes, UFOs, "
               "lightning)");
    }
}

static void part(unsigned cls, int nmb, const unsigned char *data, int len)
{
    GMPADDR *a;
    GSRVPART p;
    switch (cls) {
    case NS_CLS_PERI:
        periscopeNet(nmb, data, len);
        return;
    case NS_CLS_UFO:
        ufoNet(nmb, data, len);
        return;
    case NS_CLS_LGHT:
        weatherNetStrike(data, len);
        return;
    case NS_CLS_SPDR:
    case NS_CLS_GULL:
        if (!g_scene || !(a = gmpFindAddress(cls, nmb)))
            return;
        memset(&p, 0, sizeof(p));
        p.len = (unsigned char)len;
        p.data = data;
        gmpSendMsg(a, 0x25b, &p, NULL);
        return;
    }
}

void netSyncMsg(const GMNETMSG *m)
{
    const unsigned char *d;
    int size, kind, at = 0;
    if (!m || !m->data || m->size < 1 || !netSessionGetActive() || !netSyncOn())
        return;
    d = (const unsigned char *)m->data + 1;
    size = (int)m->size - 1;
    kind = ((const unsigned char *)m->data)[0];
    if (kind == NS_HIT) {               /* the host: a client's own car hit something */
        unsigned cls;
        unsigned short nmb;
        GMPADDR *a;
        if (gsGetMode() != 7 || size < 6 || !g_scene)
            return;
        memcpy(&cls, d, 4);
        memcpy(&nmb, d + 4, 2);
        if (cls == NS_CLS_SPDR && (a = gmpFindAddress(cls, nmb)) != NULL)
            gmpSendMsg(a, NS_MSG_HIT, NULL, NULL);
        else if (cls == NS_CLS_PERI)
            periscopeNetHit(nmb);
        return;
    }
    if (gsGetMode() != 8 || netPlayerId(m->sender) != 1 || (kind != NS_STATE && kind != NS_EVENT))
        return;
    if (!s_logged) {
        s_logged = 1;
        logMsg("NETSYNC: the host's added sync arrives (seagulls, spiders and the mod's animals, periscopes, UFOs, "
               "lightning follow the host)");
    }
    s_got += (unsigned)size;
    while (at + 7 <= size) {
        unsigned cls;
        unsigned short nmb;
        int len = d[at + 6];
        if (at + 7 + len > size)
            return;
        memcpy(&cls, d + at, 4);
        memcpy(&nmb, d + at + 4, 2);
        part(cls, nmb, d + at + 7, len);
        at += 7 + len;
    }
}

void netSyncMapEnd(void)
{
    if (s_sent || s_got || s_hits)
        logMsg("NETSYNC: the map's end: %u byte(s) sent, %u received, %u hit(s) reported", s_sent, s_got, s_hits);
    s_nState = s_nEvent = 0;
    s_sent = s_got = s_hits = 0;
    s_logged = 0;
}
