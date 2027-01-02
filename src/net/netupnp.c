/* Modern (Internet play without a server of ours; the user's request, 2026-11-15; not in the original):
 *  - UPnP: when a game is hosted with NetBind=any and [Network] NetUPnP=1, the host's UDP game port is mapped on the
 *    router by our own SSDP + SOAP client (upnpc.c; also on Windows since 2027-01-02: Windows' COM API found no router
 *    on a network of the type "Public", GitHub issue 10) and, when that gets nowhere, through Windows' own UPnP NAT COM
 *    API (NATUPnP.1: IUPnPNAT -> IStaticPortMappingCollection), on a worker thread (the menus never wait; "not
 *    available" is shown when both have failed). Our mappings carry the description
 *    "RcCarsRe <port>"; stale ones of this PC are removed at the next host start, ours at the session's end and at
 *    the exit. The external address comes from the mapping (IStaticPortMapping::get_ExternalIPAddress); it is logged
 *    and goes nowhere but into the Discord join secret. NAT-PMP / PCP are not tried.
 *  - The join secret "rcre1:<address>:<port>:<session id>" (the external address when UPnP gave one, else the LAN
 *    address, 127.0.0.1 with NetBind=loopback) and its parser; a join from outside (Discord's ACTIVITY_JOIN, the test
 *    aid RCCARSRE_DISCORDJOIN) goes through the menus' join path: Multiplayer > Join game with the address typed in,
 *    the "Connecting..." box, the lobby. */
#include <winsock2.h>
#include <ws2tcpip.h>
#ifdef _WIN32
#include <windows.h>
#include <natupnp.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "net.h"
#include "gmnet.h"
#include "chat.h"
#include "gmrdlg.h"
#include "plat.h"
#include "upnpc.h"

#ifdef _WIN32
/* (natupnp.h's GUIDs, here so that no extra import library is needed) */
static const GUID s_clsidNat = {0xae1e00aa, 0x3fd5, 0x403c, {0x8a, 0x27, 0x2b, 0xbd, 0xc3, 0x0c, 0xd0, 0xe1}};
static const GUID s_iidNat = {0xb171c812, 0xcc76, 0x485a, {0x94, 0xd8, 0xb6, 0xb3, 0xa2, 0x79, 0x4e, 0x99}};
static const GUID s_iidMapping = {0x6f10711f, 0x729b, 0x41e5, {0x93, 0xb8, 0xf2, 0x1d, 0x0f, 0x81, 0x8d, 0xf1}};
static const GUID s_iidEnumVar = {0x00020404, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};
#endif

enum { UP_IDLE, UP_RUNNING, UP_OK, UP_FAILED };
static volatile LONG s_state;
static char s_ext[64];
static char s_lan[64];
static int s_port, s_mapped, s_shown;
static DWORD s_startTick;
static HANDLE s_thread;
static UPNPDEV s_dev;               /* the router our own client mapped on */
static int s_devOk;

/* the PC's LAN address: the one of the default route's interface (a UDP socket "connected" to a TEST-NET address,
 * RFC 5737, which sends nothing), else the first non-loopback one the NET layer found */
static void lanAddress(char *out, int size)
{
    int i;
    SOCKET s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    lstrcpynA(out, "127.0.0.1", size);
    if (s != INVALID_SOCKET) {
        struct sockaddr_in to, me;
#ifdef _WIN32
        int len = sizeof(me);
#else
        socklen_t len = sizeof(me);
#endif
        memset(&to, 0, sizeof(to));
        to.sin_family = AF_INET;
        to.sin_port = htons(9);
        inet_pton(AF_INET, "192.0.2.1", &to.sin_addr);
        if (!connect(s, (struct sockaddr *)&to, sizeof(to)) && !getsockname(s, (struct sockaddr *)&me, &len) &&
            me.sin_addr.s_addr && inet_ntop(AF_INET, &me.sin_addr, out, (size_t)size)) {
            closesocket(s);
            return;
        }
        closesocket(s);
        lstrcpynA(out, "127.0.0.1", size);
    }
    for (i = 0; i < netLocalAddrCount(); i++)
        if (strncmp(netLocalAddr(i), "127.", 4)) {
            lstrcpynA(out, netLocalAddr(i), size);
            return;
        }
}

#ifdef _WIN32                       /* (the UPnP NAT COM API: Windows only; Linux: interim, see netUpnpStart) */
static int ourDesc(BSTR d)
{
    return d && !wcsncmp(d, L"RcCarsRe ", 9);
}

/* the stale mappings of ours (description "RcCarsRe <port>", internal client this PC) */
static void removeStale(IStaticPortMappingCollection *col, const wchar_t *lan)
{
    IUnknown *u = NULL;
    IEnumVARIANT *e = NULL;
    VARIANT v;
    if (FAILED(col->lpVtbl->get__NewEnum(col, &u)) || !u)
        return;
    if (SUCCEEDED(u->lpVtbl->QueryInterface(u, &s_iidEnumVar, (void **)&e)) && e) {
        VariantInit(&v);
        while (e->lpVtbl->Next(e, 1, &v, NULL) == S_OK) {
            IStaticPortMapping *m = NULL;
            if (v.vt == VT_DISPATCH && v.pdispVal &&
                SUCCEEDED(v.pdispVal->lpVtbl->QueryInterface(v.pdispVal, &s_iidMapping, (void **)&m)) && m) {
                BSTR d = NULL, client = NULL, proto = NULL;
                long ext = 0;
                m->lpVtbl->get_Description(m, &d);
                m->lpVtbl->get_InternalClient(m, &client);
                m->lpVtbl->get_Protocol(m, &proto);
                m->lpVtbl->get_ExternalPort(m, &ext);
                if (ourDesc(d) && client && !wcscmp(client, lan) && proto) {
                    if (SUCCEEDED(col->lpVtbl->Remove(col, ext, proto)))
                        logMsg("UPnP: a stale mapping of ours removed (port %ld)", ext);
                }
                SysFreeString(d);
                SysFreeString(client);
                SysFreeString(proto);
                m->lpVtbl->Release(m);
            }
            VariantClear(&v);
        }
        e->lpVtbl->Release(e);
    }
    u->lpVtbl->Release(u);
}

static IStaticPortMappingCollection *collection(IUPnPNAT **nat)
{
    IStaticPortMappingCollection *col = NULL;
    *nat = NULL;
    if (FAILED(CoCreateInstance(&s_clsidNat, NULL, CLSCTX_ALL, &s_iidNat, (void **)nat)) || !*nat)
        return NULL;
    if (FAILED((*nat)->lpVtbl->get_StaticPortMappingCollection(*nat, &col)))
        col = NULL;
    return col;
}

static int mapOwn(void);

static DWORD WINAPI mapWorker(void *param)
{
    IUPnPNAT *nat = NULL;
    IStaticPortMappingCollection *col;
    IStaticPortMapping *m = NULL;
    wchar_t lan[64], desc[32];
    BSTR bLan, bDesc, bUdp, ext = NULL;
    int ok = 0;
    (void)param;
    if (mapOwn()) {                 /* (our own client first; the COM API when it got nowhere) */
        InterlockedExchange(&s_state, UP_OK);
        return 0;
    }
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    MultiByteToWideChar(CP_ACP, 0, s_lan, -1, lan, 64);
    _snwprintf(desc, 31, L"RcCarsRe %d", s_port);
    desc[31] = 0;
    col = collection(&nat);
    {   /* (Windows finds the router in the background: the collection is NULL until then; asked again for ~4 s) */
        int tries;
        for (tries = 0; !col && tries < 8; tries++) {
            if (nat)
                nat->lpVtbl->Release(nat);
            Sleep(500);
            col = collection(&nat);
        }
    }
    if (col) {
        HRESULT hr;
        bLan = SysAllocString(lan);
        bDesc = SysAllocString(desc);
        bUdp = SysAllocString(L"UDP");
        removeStale(col, lan);
        hr = col->lpVtbl->Add(col, s_port, bUdp, s_port, bLan, VARIANT_TRUE, bDesc, &m);
        if (FAILED(hr) || !m)
            logMsg("UPnP: the router refused the mapping (0x%08lx)", (unsigned long)hr);
        if (SUCCEEDED(hr) && m) {
            if (SUCCEEDED(m->lpVtbl->get_ExternalIPAddress(m, &ext)) && ext && ext[0]) {
                WideCharToMultiByte(CP_ACP, 0, ext, -1, s_ext, sizeof(s_ext), NULL, NULL);
                ok = 1;
            }
            SysFreeString(ext);
            m->lpVtbl->Release(m);
            s_mapped = 1;
        }
        SysFreeString(bLan);
        SysFreeString(bDesc);
        SysFreeString(bUdp);
        col->lpVtbl->Release(col);
    } else
        logMsg("UPnP: no UPnP router answered (or UPnP is off on it / in Windows)");
    if (nat)
        nat->lpVtbl->Release(nat);
    CoUninitialize();
    if (ok)
        logMsg("UPnP: UDP %d mapped, the external address is %s", s_port, s_ext);
    InterlockedExchange(&s_state, ok ? UP_OK : UP_FAILED);
    return 0;
}

static DWORD WINAPI unmapWorker(void *param)
{
    IUPnPNAT *nat = NULL;
    IStaticPortMappingCollection *col;
    int port = (int)(INT_PTR)param, fault;
    if (s_devOk) {                  /* (mapped by our own client) */
        if (upnpDeletePortMapping(&s_dev, port, "UDP", &fault))
            logMsg("UPnP: the mapping of UDP %d removed", port);
        return 0;
    }
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    col = collection(&nat);
    if (col) {
        BSTR udp = SysAllocString(L"UDP");
        if (SUCCEEDED(col->lpVtbl->Remove(col, port, udp)))
            logMsg("UPnP: the mapping of UDP %d removed", port);
        SysFreeString(udp);
        col->lpVtbl->Release(col);
    }
    if (nat)
        nat->lpVtbl->Release(nat);
    CoUninitialize();
    return 0;
}
#endif

/* the same steps through our own SSDP + SOAP client (src\net\upnpc.c): the router found, UDP s_port to
 * this PC, the external address. The stale mappings of an earlier run are not looked for (the COM API's
 * enumeration); a mapping of the same port and client is simply replaced by the router.
 * 1: mapped, s_ext known; 0: nothing of ours is left on the router */
static int mapOwn(void)
{
    char desc[32];
    int fault = -1, ok = 0;
    snprintf(desc, sizeof(desc), "RcCarsRe %d", s_port);
    s_devOk = upnpDiscover(&s_dev, 3000);
    if (!s_devOk)
        logMsg("UPnP: our own search: no UPnP router answered (or UPnP is off on it)");
    else if (!upnpAddPortMapping(&s_dev, s_port, "UDP", desc, &fault))
        logMsg("UPnP: the router refused the mapping (UPnP error %d)", fault);
    else {
        ok = upnpExternalAddress(&s_dev, s_ext, sizeof(s_ext));
        if (!ok) {
            logMsg("UPnP: the router gave no external address");
            upnpDeletePortMapping(&s_dev, s_port, "UDP", &fault);
        }
    }
    s_devOk = ok;
    s_mapped = ok;
    if (ok)
        logMsg("UPnP: UDP %d mapped, the external address is %s (router %s:%d)", s_port, s_ext, s_dev.host, s_dev.port);
    return ok;
}

#ifndef _WIN32
static unsigned mapWorkerPx(void *param)
{
    (void)param;
    InterlockedExchange(&s_state, mapOwn() ? UP_OK : UP_FAILED);
    return 0;
}

static unsigned unmapWorkerPx(void *param)
{
    int port = (int)(intptr_t)param, fault = -1;
    if (s_devOk && upnpDeletePortMapping(&s_dev, port, "UDP", &fault))
        logMsg("UPnP: the mapping of UDP %d removed", port);
    return 0;
}
#endif

/* the host started a session: the mapping on a worker thread (NetBind=any, NetUPnP=1) */
void netUpnpStart(int port)
{
    if (s_state == UP_RUNNING) {    /* (a quick second host start: the last worker still asks the router) */
        logMsg("UPnP: the previous mapping is still running; not tried again for UDP %d", port);
        return;
    }
#ifdef _WIN32
    if (s_thread)
        CloseHandle(s_thread);
#else
    platThreadJoin(s_thread);       /* (the last worker is done: s_state is not UP_RUNNING) */
#endif
    s_thread = NULL;
    s_shown = 0;
    s_ext[0] = 0;
    s_port = port;
    lanAddress(s_lan, sizeof(s_lan));
    if (g_netCfg.bindLoopback || g_netCfg.bindAddr[0] || !g_netCfg.upnp) {
        InterlockedExchange(&s_state, UP_IDLE);
        return;
    }
    s_startTick = platTickCount();
#ifdef _WIN32
    InterlockedExchange(&s_state, UP_RUNNING);
    s_thread = CreateThread(NULL, 0, mapWorker, NULL, 0, NULL);
    if (!s_thread)
        InterlockedExchange(&s_state, UP_FAILED);
    logMsg("UPnP: mapping UDP %d to %s on the router (worker thread)", port, s_lan);
#else
    InterlockedExchange(&s_state, UP_RUNNING);
    s_thread = platThreadCreate(mapWorkerPx, NULL);
    if (!s_thread)
        InterlockedExchange(&s_state, UP_FAILED);
    logMsg("UPnP: mapping UDP %d to %s on the router (worker thread, SSDP + SOAP)", port, s_lan);
#endif
}

/* the session ended / the game exits: our mapping goes (at the exit waited for at most 2 s) */
void netUpnpStop(int wait)
{
#ifdef _WIN32
    HANDLE t;
#endif
    if (!s_mapped)
        return;
    s_mapped = 0;
#ifdef _WIN32
    t = CreateThread(NULL, 0, unmapWorker, (void *)(INT_PTR)s_port, 0, NULL);
    if (t) {
        if (wait)
            WaitForSingleObject(t, 2000);
        CloseHandle(t);
    }
#else
    {   /* (Linux) the removal on a thread of its own; at the exit waited for (the HTTP exchange times out in 3 s) */
        void *t = platThreadCreate(unmapWorkerPx, (void *)(intptr_t)s_port);
        if (t && wait)
            platThreadJoin(t);
        /* (not waited for: the thread ends by itself; its handle is left - one per session end) */
    }
#endif
}

/* once a frame on the host: the result as a server line in the lobby's chat (game style), once */
void netUpnpFrame(void)
{
    char text[0x80];
    LONG st = s_state;
    static int aid = -1;
    if (aid < 0) {                  /* rebuild only, a test aid (default off): RCCARSRE_UPNPTEST=1 maps NetPort once at
                                     * the start without a session (nothing listens on it), logs the answer and
                                     * removes the mapping again */
        aid = getenv("RCCARSRE_UPNPTEST") ? 1 : 0;
        if (aid) {
            s_port = netGamePort();
            lanAddress(s_lan, sizeof(s_lan));
            s_startTick = platTickCount();
            InterlockedExchange(&s_state, UP_RUNNING);
            logMsg("RCCARSRE_UPNPTEST: mapping UDP %d to %s on the router", s_port, s_lan);
#ifdef _WIN32
            s_thread = CreateThread(NULL, 0, mapWorker, NULL, 0, NULL);
#else
            s_thread = platThreadCreate(mapWorkerPx, NULL);
#endif
        }
        return;
    }
    if (aid == 1) {
        if (st == UP_RUNNING && platTickCount() - s_startTick < 15000)
            return;
        aid = 2;
        logMsg("RCCARSRE_UPNPTEST: %s after %u ms%s%s", st == UP_OK ? "mapped" : st == UP_RUNNING ? "no answer yet" :
               "not available", platTickCount() - s_startTick, st == UP_OK ? ", external address " : "", st == UP_OK ?
               s_ext : "");
        netUpnpStop(1);
        InterlockedExchange(&s_state, UP_IDLE);
        return;
    }
    /* (s_shown: 0 nothing yet, 1 "not available" shown - a late success is still shown -, 2 done) */
    if (s_shown == 2 || st == UP_IDLE || !netSessionIsHost() || gmrDialogHandler(gmpGetTopScreen()) != menuNetLobbyProc)
        return;                     /* (in the lobby only: its chat store is emptied when it opens) */
    if (st == UP_RUNNING && (s_shown || platTickCount() - s_startTick < 12000))
        return;
    if (s_shown == 1 && st != UP_OK)
        return;
    s_shown = st == UP_OK ? 2 : 1;
    if (st == UP_OK)
        _snprintf(text, sizeof(text), "[SERVER] Internet: %s:%d (UPnP)", s_ext, s_port);
    else
        _snprintf(text, sizeof(text), "[SERVER] UPnP not available: forward UDP %d by hand", s_port);
    text[sizeof(text) - 1] = 0;
    chatLocal(text, 0xffd23c);
    logMsg("UPnP: %s", text + 9);
    if (g_netCfg.serverList)
        chatLocal("[SERVER] /list shows this game to everybody on the internet list", 0xffd23c);
}

int netUpnpAddress(char *out, int size)
{
    if (s_state != UP_OK || !s_ext[0])
        return 0;
    lstrcpynA(out, s_ext, size);
    return 1;
}

/* the join secret of the hosted / joined session: rcre1:<address>:<port>:<session id> */
int netJoinSecret(char *out, int size)
{
    char addr[64];
    NETSESSION *s = netSessionGetActive();
    if (!s)
        return 0;
    if (netSessionIsHost()) {
        if (s_state == UP_OK && s_ext[0])
            lstrcpynA(addr, s_ext, sizeof(addr));
        else if (g_netCfg.bindLoopback)
            lstrcpyA(addr, "127.0.0.1");
        else
            lanAddress(addr, sizeof(addr));
        _snprintf(out, (size_t)size, "rcre1:%s:%d:%08x", addr, netGamePort(), netSessionId());
    } else {
        if (!netSessionHostAddress(addr, sizeof(addr)))
            return 0;
        _snprintf(out, (size_t)size, "rcre1:%s:%08x", addr, netSessionId());   /* (addr is "ip:port") */
    }
    out[size - 1] = 0;
    return 1;
}

/* a secret's address and port; 0 when it is not ours */
int netParseSecret(const char *secret, char *addr, int size, int *port)
{
    char buf[0x80], *a, *p, *id;
    if (!secret || strncmp(secret, "rcre1:", 6))
        return 0;
    lstrcpynA(buf, secret + 6, sizeof(buf));
    a = buf;
    if (!(p = strchr(a, ':')))
        return 0;
    *p++ = 0;
    if (!(id = strchr(p, ':')))
        return 0;
    *id = 0;
    *port = atoi(p);
    if (*port < 1 || *port > 65535 || !a[0] || strlen(a) > 63 || strspn(a, "0123456789.") != strlen(a))
        return 0;                   /* (an IPv4 address only: nothing else from outside is used) */
    lstrcpynA(addr, a, size);
    return 1;
}

/* a join from outside: the menus' join path (Multiplayer > Join game with the address, "Connecting...", the lobby) */
static char s_pendingSecret[0x80];

void netRequestJoin(const char *secret)
{
    lstrcpynA(s_pendingSecret, secret ? secret : "", sizeof(s_pendingSecret));
}

/* once a frame: a pending join starts when the main menu or the Multiplayer screen is on top (never in a race or
 * another screen: it waits) */
void netJoinFrame(void)
{
    char addr[64];
    int port;
    GMPGROUP *top;
    GMPPROC h;
    static int aid;
    if (!aid) {                     /* rebuild only, a test aid (default off): RCCARSRE_DISCORDJOIN=<secret> */
        const char *e = getenv("RCCARSRE_DISCORDJOIN");
        aid = 1;
        if (e && *e) {
            logMsg("RCCARSRE_DISCORDJOIN: a join from outside with the secret \"%s\"", e);
            netRequestJoin(e);
        }
    }
    if (!s_pendingSecret[0] || !(top = gmpGetTopScreen()) || gmpGroupIsBusy(top))
        return;
    h = gmrDialogHandler(top);
    if (h != menuMainProc && h != menuMultiProc)
        return;
    if (netSessionGetActive()) {
        logMsg("Network: a join from outside ignored: already in a session");
        s_pendingSecret[0] = 0;
        return;
    }
    if (!netParseSecret(s_pendingSecret, addr, sizeof(addr), &port)) {
        logMsg("Network: a join secret that is not ours was ignored");
        s_pendingSecret[0] = 0;
        return;
    }
    s_pendingSecret[0] = 0;
    logMsg("Network: joining %s:%d from outside (Discord)", addr, port);
    _snprintf(g_netCfg.autoMode, sizeof(g_netCfg.autoMode), "join:%s:%d", addr, port);
    g_netCfg.autoJoinOnly = 1;      /* (the test aid's join path: the Join page with the address, its Connect; no
                                     * Ready / Race by itself) */
    if (h == menuMainProc)
        gmpGroupSendMsg(top, 0x89, (void *)menuMultiProc, NULL);   /* the main menu pushes Multiplayer, which then
                                                                     * opens Join game (menuNetAutoMulti) */
}

/* the join from outside reached the lobby or failed: the test aid's join mode ends */
void netJoinDone(void)
{
    if (g_netCfg.autoJoinOnly) {
        g_netCfg.autoJoinOnly = 0;
        g_netCfg.autoMode[0] = 0;
    }
}
