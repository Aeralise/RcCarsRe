/* The mods' game modes in a network race (modern, not in the original game: the user's wish 2026-11-18, "phase 2"
 * of the game modes; Lua API 1.5). The session's mode is the host's choice (the lobby's /mode, gmnet.c 'MODE' in the
 * session TLV). In the race every machine runs the mode's script, but only the host's decides (rc.mode.host()):
 * what it decides it tells with rc.mode.send(name, ...), which calls onModeEvent(name, ...) on the host at once and
 * on every client when the message arrives; the scripts change the round's state (teams, models, frozen cars, list
 * texts, the timer, the finish) in onModeEvent, so every machine makes the same calls. What only a car's own
 * machine knows goes to the host: its car-car contacts and its blocked resets.
 *
 * One table message, net id 0x20 (GNET 0x406), guaranteed; the first byte is the kind:
 *   1 BEGIN    host -> all     {char id[32]; "key=value\n" ... 0}: the mode and the host's values of the mod's
 *                              options (those not declared perPlayer); sent before the level loads
 *   2 EVENT    host -> all     the packed arguments of rc.mode.send (luamod.c)
 *   3 CONTACT  client -> host  {u8 a, u8 b, float km/h}: a contact of the sender's own car (one a pair per 0.1 s)
 *   4 BLOCKED  client -> host  {u8 car, char why[16]}: the game's reset of the sender's car the mode blocked
 *   5 RESPAWN  host -> all     {u8 car}: rc.mode.respawnCar for a car of another machine (its owner does it)
 *   6 NOMODE   client -> host  {char id[32]}: the sender has no mod that registers the session's mode
 * A client takes 1 / 2 / 5 only from the host (wire id 1); the host takes 3 / 4 only about the sender's own car
 * (racer i = the start slot i, racers.c). Nothing here runs outside the network modes 7 / 8. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "net.h"
#include "gmnet.h"
#include "gameinfo.h"
#include "players.h"
#include "racelogic.h"
#include "racers.h"
#include "luamod.h"
#include "luamode.h"

enum { NM_BEGIN = 1, NM_EVENT, NM_CONTACT, NM_BLOCKED, NM_RESPAWN, NM_NOMODE };
#define NM_NETID 0x20
#define NM_MAX 1000                 /* a message's bytes after the kind (NET_MAX_PAYLOAD 0x400) */

static char s_optId[32];            /* a client: the mode the host's option values belong to */
static char s_opt[NM_MAX];          /* "key=value\n" ... */
static unsigned s_pairAt[MODE_CARS][MODE_CARS];

/* 0 no network race, 1 the host, 2 a client */
int netModeRole(void)
{
    int mode = gsGetMode();
    return mode == 7 ? 1 : mode == 8 ? 2 : 0;
}

static int localCar(void)
{
    struct RACECAR *c = racersPlayerCar(0);
    return c ? c->index : -1;
}

/* the racer a player drives: the start slot of its record */
static int carOfPlayer(NETPLAYER *p)
{
    int i = gmRaceNetIndexOf(p);
    return i < 0 ? -1 : gmRaceNetGetSlot(i);
}

static void sendMsg(NETPLAYER *to, int kind, const void *data, int size)
{
    unsigned char b[NM_MAX + 1];
    if (size < 0 || size > NM_MAX)
        return;
    b[0] = (unsigned char)kind;
    if (size)
        memcpy(b + 1, data, (size_t)size);
    gmNetSend0(to, NM_NETID, b, size + 1, NETSEND_GUARANTEED | (to == NET_TO_ALL ? NETSEND_NOLOOPBACK : 0));
}

static void sendHost(int kind, const void *data, int size)
{
    int i, n = gmRaceNetCount();
    for (i = 0; i < n; i++)             /* the record whose player has the wire id 1 */
        if (netPlayerId(gmRaceNetPlayer(i)) == 1)
            sendMsg(gmRaceNetPlayer(i), kind, data, size);
}

/* the host, when the race's start hand-shake begins: the mode's id and the mod's shared option values */
void netModeHostBegin(void)
{
    unsigned char b[NM_MAX];
    const char *id = gmRaceNetGetMode();
    int n;
    if (netModeRole() != 1)
        return;
    memset(b, 0, sizeof(b));
    lstrcpynA((char *)b, id, 32);
    n = id[0] ? luaModeOptionsPack(id, (char *)b + 32, (int)sizeof(b) - 33) : 0;
    sendMsg(NET_TO_ALL, NM_BEGIN, b, 32 + n + 1);
    logMsg("Game modes (network): the race's mode \"%s\" and %i byte(s) of option values to the clients",
           id[0] ? id : "race", n);
}

/* a client: the host's value of the mode's mod option, NULL when it sent none */
const char *netModeOption(const char *modeId, const char *key, char *out, int size)
{
    const char *p = s_opt;
    size_t kl = strlen(key);
    if (netModeRole() != 2 || !modeId || _stricmp(modeId, s_optId))
        return NULL;
    while (*p) {
        const char *e = strchr(p, '\n');
        size_t len = e ? (size_t)(e - p) : strlen(p);
        if (len > kl && !strncmp(p, key, kl) && p[kl] == '=') {
            size_t vl = len - kl - 1;
            if (vl >= (size_t)size)
                vl = (size_t)size - 1;
            memcpy(out, p + kl + 1, vl);
            out[vl] = 0;
            return out;
        }
        if (!e)
            break;
        p = e + 1;
    }
    return NULL;
}

/* the host's script: rc.mode.send's packed arguments to the clients */
int netModeSendEvent(const void *blob, int size)
{
    if (netModeRole() != 1 || size < 1 || size > NM_MAX)
        return 0;
    sendMsg(NET_TO_ALL, NM_EVENT, blob, size);
    return 1;
}

/* a client: a contact of its own car with another, for the host's onCollision */
void netModeReportContact(int a, int b, float kmh)
{
    unsigned char m[6];
    unsigned now = platTicksMs();
    int me = localCar();
    if (netModeRole() != 2 || !modeActive() || a < 0 || b < 0 || a >= MODE_CARS || b >= MODE_CARS || a == b ||
        (a != me && b != me))
        return;
    if (now - s_pairAt[a][b] < 100)
        return;
    s_pairAt[a][b] = s_pairAt[b][a] = now;
    m[0] = (unsigned char)a;
    m[1] = (unsigned char)b;
    memcpy(m + 2, &kmh, 4);
    sendHost(NM_CONTACT, m, 6);
}

/* a client: the game's reset of its own car the mode blocked (the host's onRespawnBlocked decides) */
void netModeReportBlocked(int car, const char *why)
{
    unsigned char m[17];
    if (netModeRole() != 2 || car != localCar())
        return;
    memset(m, 0, sizeof(m));
    m[0] = (unsigned char)car;
    lstrcpynA((char *)m + 1, why, 16);
    sendHost(NM_BLOCKED, m, 17);
    logLevel(5, "Game modes (network): the blocked reset of the own car %i (%s) told to the host\n", car, why);
}

/* the host: rc.mode.respawnCar for another machine's car */
void netModeSendRespawn(int car)
{
    unsigned char c = (unsigned char)car;
    if (netModeRole() == 1)
        sendMsg(NET_TO_ALL, NM_RESPAWN, &c, 1);
}

/* a client without the session's mode: the host is told (it shows a line to everybody) */
void netModeReportMissing(const char *id)
{
    char m[32];
    char line[0x80];
    if (netModeRole() != 2)
        return;
    memset(m, 0, sizeof(m));
    lstrcpynA(m, id, sizeof(m));
    sendHost(NM_NOMODE, m, sizeof(m));
    _snprintf(line, sizeof(line) - 1, "[SERVER] this game needs the mod of the game mode \"%s\"", m);
    line[sizeof(line) - 1] = 0;
    netAdminLocal(line);
}

/* GNET 0x406: net id 0x20 */
void netModeMsg(const GMNETMSG *m)
{
    const unsigned char *d;
    int size, role = netSessionIsHost() ? 1 : 2, kind, car;
    if (!m || !m->data || m->size < 1 || !netSessionGetActive())
        return;
    d = (const unsigned char *)m->data + 1;
    size = (int)m->size - 1;
    kind = ((const unsigned char *)m->data)[0];
    if (size > NM_MAX)
        return;
    if (role == 2) {                    /* a client: the host's messages only */
        if (netPlayerId(m->sender) != 1)
            return;
        switch (kind) {
        case NM_BEGIN:
            if (size < 33)
                return;
            memcpy(s_optId, d, 32);
            s_optId[31] = 0;
            memset(s_opt, 0, sizeof(s_opt));
            memcpy(s_opt, d + 32, (size_t)(size - 32 < (int)sizeof(s_opt) - 1 ? size - 32 : (int)sizeof(s_opt) - 1));
            logMsg("Game modes (network): the host's mode \"%s\" with %i byte(s) of option values",
                   s_optId[0] ? s_optId : "race", (int)strlen(s_opt));
            break;
        case NM_EVENT:
            luaNetModeEvent(d, size);
            break;
        case NM_RESPAWN:
            if (size >= 1 && d[0] == localCar() && modeActive()) {
                logLevel(5, "Game modes (network): the host puts the own car %i back on the road\n", d[0]);
                modeRespawnCar(d[0]);
            }
            break;
        }
        return;
    }
    car = carOfPlayer(m->sender);       /* the host: a client's reports about its own car */
    switch (kind) {
    case NM_CONTACT: {
        float kmh;
        if (size < 6 || car < 0 || !modeActive() || d[0] >= MODE_CARS || d[1] >= MODE_CARS || d[0] == d[1] ||
            (d[0] != car && d[1] != car))
            return;
        memcpy(&kmh, d + 2, 4);
        if (!(kmh >= 0.0f && kmh < 1000.0f))
            return;
        luaEvCollision(d[0], d[1], kmh);
        break;
    }
    case NM_BLOCKED: {
        char why[16];
        if (size < 17 || car < 0 || d[0] != car || !modeActive())
            return;
        memcpy(why, d + 1, 16);
        why[15] = 0;
        logLevel(5, "Game modes (network): racer %i tells its blocked reset (%s)\n", car, why);
        modeNetBlocked(car, why);
        break;
    }
    case NM_NOMODE: {
        char id[32], line[0x80];
        int i = gmRaceNetIndexOf(m->sender);
        if (size < 32 || i < 0)
            return;
        memcpy(id, d, 32);
        id[31] = 0;
        _snprintf(line, sizeof(line) - 1, "%s does not have the mod of the game mode \"%s\"", gmRaceNetName(i), id);
        line[sizeof(line) - 1] = 0;
        logWarn("Game modes (network): %s", line);
        netAdminSay(line);
        break;
    }
    }
}
