/* A small UPnP IGD client (new code, not in the original; 2026-11-17; src\net\upnpc.c): SSDP discovery of the
 * router's WANIPConnection / WANPPPConnection service, its description, and the SOAP actions AddPortMapping,
 * DeletePortMapping, GetExternalIPAddress over plain BSD sockets. Used by netupnp.c in the Linux build (Windows keeps
 * its own UPnP NAT COM API). The parsers are separate for the offline test (tools\upnptest.c). */
#ifndef UPNPC_H
#define UPNPC_H

typedef struct UPNPDEV {
    char host[64];                  /* the control URL's host (an IPv4 address) */
    int port;
    char path[256];                 /* the control URL's path */
    char service[96];               /* the service type */
    char lan[64];                   /* our address towards the router */
} UPNPDEV;

/* the parsers (no I/O) */
int upnpParseSsdp(const char *resp, char *location, int size);        /* 1: a LOCATION of an IGD answer */
int upnpParseUrl(const char *url, char *host, int hostSize, int *port, char *path, int pathSize);
/* the description: the first WANIPConnection (else WANPPPConnection) service's controlURL, made absolute against
 * URLBase or the description's own location */
int upnpParseDescription(const char *xml, const char *location, UPNPDEV *dev);
/* a SOAP answer: HTTP 200 -> 1 (the element's text into out when tag is given); a fault -> 0 and *fault its
 * errorCode (-1 none) */
int upnpParseSoap(const char *resp, const char *tag, char *out, int size, int *fault);
/* the SOAP request of an action (the body's arguments as "<Name>value</Name>..." text) */
int upnpBuildSoap(char *out, int size, const UPNPDEV *dev, const char *action, const char *args);

/* the network (blocking; call from a worker thread) */
int upnpDiscover(UPNPDEV *dev, int timeoutMs);
int upnpAddPortMapping(const UPNPDEV *dev, int port, const char *proto, const char *desc, int *fault);
int upnpDeletePortMapping(const UPNPDEV *dev, int port, const char *proto, int *fault);
int upnpExternalAddress(const UPNPDEV *dev, char *out, int size);

#endif
