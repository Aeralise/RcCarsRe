/* A small UPnP IGD client (new code, not in the original; 2026-11-17; include\upnpc.h): the router's port mapping without
 * Windows' UPnP NAT COM API (netupnp.c):
 *   - SSDP: an M-SEARCH for the WANIPConnection:1 / WANPPPConnection:1 services (and the IGD device) to
 *     239.255.255.250:1900 over UDP; the first answer's LOCATION;
 *   - the description (HTTP/1.0 GET): the service's controlURL (absolute against URLBase or the location);
 *   - SOAP over HTTP/1.0 POST: AddPortMapping (the same external and internal port, our LAN address, enabled, lease
 *     0 = permanent until deleted, as the COM API's Add), DeletePortMapping, GetExternalIPAddress.
 * IPv4 only; no HTTP chunked bodies are expected (HTTP/1.0 requests). The parsers have no I/O (tools\upnptest.c tests
 * them offline). */
#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#else
#include <winsock2.h>               /* (compat\linux: the BSD calls under Winsock's names) */
#include <ws2tcpip.h>
#include <poll.h>
#endif
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "upnpc.h"

#define SSDP_ADDR "239.255.255.250"
#define SSDP_PORT 1900

static int strncasecmp_(const char *a, const char *b, size_t n);

/* a header's value (case-insensitive name at a line start) */
static int header(const char *resp, const char *name, char *out, int size)
{
    const char *p = resp;
    size_t n = strlen(name);
    while (p && *p) {
        if (!strncasecmp_(p, name, n) && p[n] == ':') {
            const char *v = p + n + 1, *e;
            int len;
            while (*v == ' ' || *v == '\t')
                v++;
            for (e = v; *e && *e != '\r' && *e != '\n'; e++)
                ;
            len = (int)(e - v) < size - 1 ? (int)(e - v) : size - 1;
            memcpy(out, v, (size_t)len);
            out[len] = 0;
            return 1;
        }
        p = strchr(p, '\n');
        if (p)
            p++;
    }
    return 0;
}

static int strncasecmp_(const char *a, const char *b, size_t n)
{
    size_t i;
    for (i = 0; i < n; i++) {
        int x = tolower((unsigned char)a[i]), y = tolower((unsigned char)b[i]);
        if (x != y || !x)
            return x - y;
    }
    return 0;
}

static const char *stristr_(const char *h, const char *n)
{
    size_t l = strlen(n);
    for (; *h; h++)
        if (!strncasecmp_(h, n, l))
            return h;
    return NULL;
}

int upnpParseSsdp(const char *resp, char *location, int size)
{
    char st[160];
    if (strncmp(resp, "HTTP/1.", 7) || !strstr(resp, " 200"))
        return 0;
    if (header(resp, "ST", st, sizeof(st)) && !stristr_(st, "InternetGatewayDevice") &&
        !stristr_(st, "WANIPConnection") && !stristr_(st, "WANPPPConnection"))
        return 0;
    return header(resp, "LOCATION", location, size);
}

int upnpParseUrl(const char *url, char *host, int hostSize, int *port, char *path, int pathSize)
{
    const char *p = url, *h, *e;
    int len;
    if (strncasecmp_(p, "http://", 7))
        return 0;
    h = p + 7;
    for (e = h; *e && *e != ':' && *e != '/'; e++)
        ;
    len = (int)(e - h) < hostSize - 1 ? (int)(e - h) : hostSize - 1;
    memcpy(host, h, (size_t)len);
    host[len] = 0;
    *port = 80;
    if (*e == ':') {
        *port = atoi(e + 1);
        while (*e && *e != '/')
            e++;
    }
    snprintf(path, (size_t)pathSize, "%s", *e ? e : "/");
    return host[0] != 0 && *port > 0;
}

/* the text of the first <tag> after p (up to its end tag), NULL none */
static const char *element(const char *p, const char *tag, char *out, int size)
{
    char open[64], close[64];
    const char *s, *e;
    int len;
    snprintf(open, sizeof(open), "<%s>", tag);
    snprintf(close, sizeof(close), "</%s>", tag);
    if (!(s = stristr_(p, open)))
        return NULL;
    s += strlen(open);
    if (!(e = stristr_(s, close)))
        return NULL;
    while (s < e && isspace((unsigned char)*s))
        s++;
    len = (int)(e - s);
    while (len > 0 && isspace((unsigned char)s[len - 1]))
        len--;
    len = len < size - 1 ? len : size - 1;
    memcpy(out, s, (size_t)len);
    out[len] = 0;
    return e;
}

int upnpParseDescription(const char *xml, const char *location, UPNPDEV *dev)
{
    static const char *const kinds[2] = {"WANIPConnection", "WANPPPConnection"};
    char base[256], ctl[256], type[96], url[600];
    const char *p;
    int k;
    if (!element(xml, "URLBase", base, sizeof(base)) || !base[0])
        snprintf(base, sizeof(base), "%s", location);
    for (k = 0; k < 2; k++)
        for (p = xml; (p = stristr_(p, "<service>")) != NULL; p++) {
            const char *end = stristr_(p, "</service>");
            if (!end || !element(p, "serviceType", type, sizeof(type)) || !stristr_(type, kinds[k]))
                continue;
            if (!element(p, "controlURL", ctl, sizeof(ctl)) || stristr_(p, "<controlURL>") > end)
                continue;
            if (!strncasecmp_(ctl, "http://", 7))
                snprintf(url, sizeof(url), "%s", ctl);
            else {
                char host[64], path[256];
                int port;
                if (!upnpParseUrl(base, host, sizeof(host), &port, path, sizeof(path)))
                    return 0;
                snprintf(url, sizeof(url), "http://%s:%d%s%s", host, port, ctl[0] == '/' ? "" : "/", ctl);
            }
            snprintf(dev->service, sizeof(dev->service), "%s", type);
            return upnpParseUrl(url, dev->host, sizeof(dev->host), &dev->port, dev->path, sizeof(dev->path));
        }
    return 0;
}

int upnpParseSoap(const char *resp, const char *tag, char *out, int size, int *fault)
{
    char code[16];
    *fault = -1;
    if (!strncmp(resp, "HTTP/1.", 7) && !strncmp(resp + 8, " 200", 4)) {
        if (tag && out && !element(resp, tag, out, size))
            out[0] = 0;
        return 1;
    }
    if (element(resp, "errorCode", code, sizeof(code)))
        *fault = atoi(code);
    return 0;
}

int upnpBuildSoap(char *out, int size, const UPNPDEV *dev, const char *action, const char *args)
{
    char body[1024];
    int n = snprintf(body, sizeof(body),
                     "<?xml version=\"1.0\"?>\r\n"
                     "<s:Envelope xmlns:s=\"http://schemas.xmlsoap.org/soap/envelope/\" "
                     "s:encodingStyle=\"http://schemas.xmlsoap.org/soap/encoding/\">"
                     "<s:Body><u:%s xmlns:u=\"%s\">%s</u:%s></s:Body></s:Envelope>\r\n",
                     action, dev->service, args, action);
    if (n <= 0 || n >= (int)sizeof(body))
        return 0;
    n = snprintf(out, (size_t)size,
                 "POST %s HTTP/1.0\r\nHost: %s:%d\r\nContent-Type: text/xml; charset=\"utf-8\"\r\n"
                 "Content-Length: %d\r\nSOAPAction: \"%s#%s\"\r\nConnection: close\r\n\r\n%s",
                 dev->path, dev->host, dev->port, n, dev->service, action, body);
    return n > 0 && n < size ? n : 0;
}

/* ---- the network ---- */

static int waitReadable(SOCKET s, int ms)
{
#ifdef _WIN32
    fd_set r;
    struct timeval tv;
    FD_ZERO(&r);
    FD_SET(s, &r);
    tv.tv_sec = ms / 1000;
    tv.tv_usec = (ms % 1000) * 1000;
    return select((int)s + 1, &r, NULL, NULL, &tv) > 0;
#else
    struct pollfd p;
    p.fd = s, p.events = POLLIN, p.revents = 0;
    return poll(&p, 1, ms) > 0;
#endif
}

/* one HTTP/1.0 exchange: the whole answer (headers and body) into out; 1 when something came */
static int http(const char *host, int port, const char *req, int reqLen, char *out, int size)
{
    struct sockaddr_in a;
    SOCKET s;
    int got = 0, n;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons((unsigned short)port);
    if (inet_pton(AF_INET, host, &a.sin_addr) != 1)
        return 0;
    s = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (s == INVALID_SOCKET)
        return 0;
    if (connect(s, (struct sockaddr *)&a, sizeof(a)) || send(s, req, reqLen, 0) != reqLen) {
        closesocket(s);
        return 0;
    }
    while (got < size - 1 && waitReadable(s, 3000) && (n = recv(s, out + got, size - 1 - got, 0)) > 0)
        got += n;
    closesocket(s);
    out[got] = 0;
    return got > 0;
}

int upnpDiscover(UPNPDEV *dev, int timeoutMs)
{
    static const char *const st[3] = {"urn:schemas-upnp-org:service:WANIPConnection:1",
                                      "urn:schemas-upnp-org:service:WANPPPConnection:1",
                                      "urn:schemas-upnp-org:device:InternetGatewayDevice:1"};
    struct sockaddr_in to, me;
    SOCKET s;
    char req[300], resp[2048], loc[300], host[64], path[256], *xml;
    int i, port, ok = 0, waited = 0;
#ifdef _WIN32
    int len = sizeof(me);
#else
    socklen_t len = sizeof(me);
#endif
    memset(dev, 0, sizeof(*dev));
    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s == INVALID_SOCKET)
        return 0;
    {   /* the search leaves on the default route's network, not on a VPN's or a virtual machine's (a UDP socket
         * "connected" to a TEST-NET address, which sends nothing) */
        SOCKET r = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
        if (r != INVALID_SOCKET) {
            memset(&to, 0, sizeof(to));
            to.sin_family = AF_INET;
            to.sin_port = htons(9);
            inet_pton(AF_INET, "192.0.2.1", &to.sin_addr);
            if (!connect(r, (struct sockaddr *)&to, sizeof(to)) && !getsockname(r, (struct sockaddr *)&me, &len))
                setsockopt(s, IPPROTO_IP, IP_MULTICAST_IF, (const char *)&me.sin_addr, sizeof(me.sin_addr));
            closesocket(r);
            len = sizeof(me);
        }
    }
    memset(&to, 0, sizeof(to));
    to.sin_family = AF_INET;
    to.sin_port = htons(SSDP_PORT);
    inet_pton(AF_INET, SSDP_ADDR, &to.sin_addr);
    for (i = 0; i < 3; i++) {
        int n = snprintf(req, sizeof(req), "M-SEARCH * HTTP/1.1\r\nHOST: %s:%d\r\nMAN: \"ssdp:discover\"\r\nMX: 2\r\n"
                                           "ST: %s\r\n\r\n", SSDP_ADDR, SSDP_PORT, st[i]);
        sendto(s, req, n, 0, (struct sockaddr *)&to, sizeof(to));
    }
    loc[0] = 0;
    while (!loc[0] && waited < timeoutMs) {
        int n;
        if (!waitReadable(s, 250)) {
            waited += 250;
            continue;
        }
        n = recv(s, resp, sizeof(resp) - 1, 0);
        if (n <= 0)
            break;
        resp[n] = 0;
        upnpParseSsdp(resp, loc, sizeof(loc));
    }
    closesocket(s);
    if (!loc[0] || !upnpParseUrl(loc, host, sizeof(host), &port, path, sizeof(path)))
        return 0;
    xml = (char *)malloc(0x10000);
    if (!xml)
        return 0;
    {
        int n = snprintf(req, sizeof(req), "GET %s HTTP/1.0\r\nHost: %s:%d\r\nConnection: close\r\n\r\n", path, host,
                         port);
        ok = http(host, port, req, n, xml, 0x10000) && upnpParseDescription(xml, loc, dev);
    }
    free(xml);
    if (!ok)
        return 0;
    /* our address towards the router: a UDP socket "connected" to it (nothing is sent) */
    s = socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    snprintf(dev->lan, sizeof(dev->lan), "0.0.0.0");
    if (s != INVALID_SOCKET) {
        memset(&to, 0, sizeof(to));
        to.sin_family = AF_INET;
        to.sin_port = htons((unsigned short)dev->port);
        inet_pton(AF_INET, dev->host, &to.sin_addr);
        if (!connect(s, (struct sockaddr *)&to, sizeof(to)) && !getsockname(s, (struct sockaddr *)&me, &len))
            inet_ntop(AF_INET, &me.sin_addr, dev->lan, sizeof(dev->lan));
        closesocket(s);
    }
    return 1;
}

static int action(const UPNPDEV *dev, const char *name, const char *args, const char *tag, char *out, int size,
                  int *fault)
{
    char req[2048], *resp;
    int n = upnpBuildSoap(req, sizeof(req), dev, name, args), ok = 0;
    *fault = -1;
    if (!n || !(resp = (char *)malloc(0x4000)))
        return 0;
    if (http(dev->host, dev->port, req, n, resp, 0x4000))
        ok = upnpParseSoap(resp, tag, out, size, fault);
    free(resp);
    return ok;
}

int upnpAddPortMapping(const UPNPDEV *dev, int port, const char *proto, const char *desc, int *fault)
{
    char args[600];
    snprintf(args, sizeof(args),
             "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort><NewProtocol>%s</NewProtocol>"
             "<NewInternalPort>%d</NewInternalPort><NewInternalClient>%s</NewInternalClient>"
             "<NewEnabled>1</NewEnabled><NewPortMappingDescription>%s</NewPortMappingDescription>"
             "<NewLeaseDuration>0</NewLeaseDuration>", port, proto, port, dev->lan, desc);
    return action(dev, "AddPortMapping", args, NULL, NULL, 0, fault);
}

int upnpDeletePortMapping(const UPNPDEV *dev, int port, const char *proto, int *fault)
{
    char args[200];
    snprintf(args, sizeof(args), "<NewRemoteHost></NewRemoteHost><NewExternalPort>%d</NewExternalPort>"
                                 "<NewProtocol>%s</NewProtocol>", port, proto);
    return action(dev, "DeletePortMapping", args, NULL, NULL, 0, fault);
}

int upnpExternalAddress(const UPNPDEV *dev, char *out, int size)
{
    int fault;
    out[0] = 0;
    return action(dev, "GetExternalIPAddress", "", "NewExternalIPAddress", out, size, &fault) && out[0];
}
