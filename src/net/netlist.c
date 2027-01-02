/* The internet server list (new code, not in the original; 2027-01-02, GitHub issue 5). No server of our own: a host posts its
 * address to the project's GitHub page by itself (/list in the lobby's chat puts the line on the clipboard and opens the page),
 * a workflow there asks each posted game whether it answers and publishes the living ones as a small text file
 * (tools\serverlist). The join screen reads that file, once a minute while it is open, and asks the games on it as it asks the
 * LAN (net.c sendQueries): only a game that answers gets a row, so an old list does no harm. Nothing about the player is
 * sent: it is one plain download. [Network] NetServerList=0: never.
 *  the file: "RCRELIST1", then a line "a.b.c.d port" per game.
 * Test aid (default off): RCCARSRE_SERVERLIST=<a file's path> is read in its place (private addresses allowed);
 * =web: the real one although NetBind is loopback. */
#include <winsock2.h>
#include <ws2tcpip.h>
#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#include <shellapi.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "net.h"
#include "netlist.h"
#include "plat.h"
#include "version.h"

#define LIST_HOST "frankhun88453.github.io"
#define LIST_PATH "/RcCarsRe/servers.txt"
#define LIST_PAGE "https://frankhun88453.github.io/RcCarsRe/"
#define LIST_MAX 32
#define LIST_EVERY 60000

typedef struct LISTED {
    unsigned long ip;
    int port;
} LISTED;

static LISTED s_list[LIST_MAX], s_new[LIST_MAX];
static int s_n, s_nNew;
static volatile LONG s_state;       /* 0 idle, 1 the worker runs, 2 s_new is ready, 3 it failed */
static unsigned s_at;
static int s_asked, s_told;

/* an address of the internet (not this PC's, a LAN's, a multicast one): nothing else is ever asked */
static int isPublic(unsigned long ip)
{
    unsigned long a = ntohl(ip);
    unsigned b = (unsigned)(a >> 24), c = (unsigned)(a >> 16) & 0xff;
    return !(b == 0 || b == 10 || b == 127 || b >= 224 || (b == 100 && (c & 0xc0) == 64) || (b == 169 && c == 254) ||
             (b == 172 && (c & 0xf0) == 16) || (b == 192 && c == 168) || (b == 198 && (c & 0xfe) == 18));
}

static int parse(const char *t, int test)
{
    int n = 0;
    if (strncmp(t, "RCRELIST1", 9))
        return -1;
    while ((t = strchr(t, '\n')) != NULL && n < LIST_MAX) {
        char a[16];
        int port;
        struct in_addr ip;
        if (sscanf(++t, "%15[0-9.] %d", a, &port) != 2 || port < 1024 || port > 65535 || inet_pton(AF_INET, a, &ip) != 1)
            continue;
        if (!test && !isPublic(ip.s_addr))
            continue;
        s_new[n].ip = ip.s_addr;
        s_new[n++].port = port;
    }
    return n;
}

static int fetch(char *out, int size)
{
    int got = 0;
#ifdef _WIN32
    HINTERNET s, c = NULL, r = NULL;
    DWORD st = 0, n = sizeof(st), k;
    s = WinHttpOpen(L"RcCarsRe", WINHTTP_ACCESS_TYPE_DEFAULT_PROXY, WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (!s)
        return 0;
    WinHttpSetTimeouts(s, 5000, 5000, 5000, 5000);
    if ((c = WinHttpConnect(s, L"" LIST_HOST, INTERNET_DEFAULT_HTTPS_PORT, 0)) != NULL &&
        (r = WinHttpOpenRequest(c, L"GET", L"" LIST_PATH, NULL, WINHTTP_NO_REFERER, WINHTTP_DEFAULT_ACCEPT_TYPES,
                                WINHTTP_FLAG_SECURE | WINHTTP_FLAG_REFRESH)) != NULL &&
        WinHttpSendRequest(r, WINHTTP_NO_ADDITIONAL_HEADERS, 0, WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
        WinHttpReceiveResponse(r, NULL) &&
        WinHttpQueryHeaders(r, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER, WINHTTP_HEADER_NAME_BY_INDEX, &st, &n,
                            WINHTTP_NO_HEADER_INDEX) && st == 200)
        while (got < size - 1 && WinHttpReadData(r, out + got, (DWORD)(size - 1 - got), &k) && k)
            got += (int)k;
    if (r)
        WinHttpCloseHandle(r);
    if (c)
        WinHttpCloseHandle(c);
    WinHttpCloseHandle(s);
#else
    FILE *f = popen("curl -fsS --max-time 10 https://" LIST_HOST LIST_PATH " 2>/dev/null", "r");   /* (a constant line) */
    if (!f)
        return 0;
    got = (int)fread(out, 1, (size_t)size - 1, f);
    pclose(f);
#endif
    out[got] = 0;
    return got;
}

static unsigned worker(void *arg)
{
    static char text[4096];
    const char *aid = getenv("RCCARSRE_SERVERLIST");
    if (aid && !strcmp(aid, "web"))
        aid = NULL;
    int n = 0;
    (void)arg;
    text[0] = 0;
    if (aid && *aid) {
        FILE *f = fopen(aid, "rb");
        if (f) {
            n = (int)fread(text, 1, sizeof(text) - 1, f);
            fclose(f);
        }
        text[n] = 0;
    } else
        fetch(text, sizeof(text));
    s_nNew = parse(text, aid && *aid);
    InterlockedExchange(&s_state, s_nNew >= 0 ? 2 : 3);
    return 0;
}

void netListPoll(void)
{
    static void *thread;
    LONG st = s_state;
    if (!g_netCfg.serverList || (g_netCfg.bindLoopback && !getenv("RCCARSRE_SERVERLIST")))
        return;
    if (st >= 2) {
        if (thread)
            platThreadJoin(thread);     /* (it has ended: no wait) */
        thread = NULL;
        if (st == 2) {
            memcpy(s_list, s_new, sizeof(s_list));
            if (s_n != s_nNew || !s_told)
                logMsg("NET: the internet list has %i game(s)", s_nNew);
            s_n = s_nNew;
        } else if (!s_told)
            logMsg("NET: the internet list could not be read");
        s_told = 1;
        InterlockedExchange(&s_state, 0);
        return;
    }
    if (st || (s_asked && platTickCount() - s_at < LIST_EVERY))
        return;
    s_asked = 1;
    s_at = platTickCount();
    InterlockedExchange(&s_state, 1);
    if (!(thread = platThreadCreate(worker, NULL)))
        InterlockedExchange(&s_state, 0);
}

int netListGet(int i, unsigned long *ip, int *port)
{
    if (!g_netCfg.serverList || i < 0 || i >= s_n)
        return 0;
    *ip = s_list[i].ip;
    *port = s_list[i].port;
    return 1;
}

int netListShare(const char *addr, int port, char *text, int size)
{
    char line[64];
    struct in_addr ip;
    int known = inet_pton(AF_INET, addr, &ip) == 1 && isPublic(ip.s_addr);
    _snprintf(line, sizeof(line), "%s:%d", known ? addr : "YOUR.IP.ADDRESS.HERE", port);
    line[sizeof(line) - 1] = 0;
    if (!platClipboardSet(line) || !platOpenUrl(LIST_PAGE "#host")) {
        _snprintf(text, (size_t)size, "[SERVER] Post %s at " LIST_PAGE, known ? line : "your address");
        text[size - 1] = 0;
        return 0;
    }
    _snprintf(text, (size_t)size, known ? "[SERVER] Address copied: paste it on the page in your browser (GitHub login needed)" :
              "[SERVER] Put your public IP address into the copied line, post it on the page in your browser");
    text[size - 1] = 0;
    return 1;
}
