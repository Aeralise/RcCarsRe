/* compat\linux\winsock2.h - Winsock 2's spellings of the BSD socket API the rebuild's network code uses (new code,
 * not in the original; 2026-11-17, _re\research\reimpl\linux.md). The calls are the same functions under other
 * names (closesocket = close, ioctlsocket = ioctl, WSAGetLastError = errno); WSAStartup / WSACleanup have nothing to
 * do; WSAIoctl's only use (SIO_UDP_CONNRESET: no ECONNRESET for datagrams to closed ports) is a Windows quirk that
 * Linux does not have, so it succeeds without doing anything. */
#ifndef RCRE_COMPAT_WINSOCK2_H
#define RCRE_COMPAT_WINSOCK2_H

#include "windows.h"
#include <errno.h>
#include <netdb.h>
#include <unistd.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/types.h>

typedef int SOCKET;
#define INVALID_SOCKET (-1)
#define SOCKET_ERROR (-1)
#define WSAEWOULDBLOCK EWOULDBLOCK
#define WSAECONNRESET ECONNRESET
#define IOC_VENDOR 0x18000000
#define _WSAIOW(x, y) (0x80000000 | (x) | (y))

typedef struct WSADATA {
    WORD wVersion, wHighVersion;
} WSADATA;

static inline int WSAStartup(WORD v, WSADATA *d)
{
    d->wVersion = d->wHighVersion = v;
    return 0;
}

static inline int WSACleanup(void)
{
    return 0;
}

static inline int WSAGetLastError(void)
{
    return errno;
}

static inline int closesocket(SOCKET s)
{
    return close(s);
}

static inline int ioctlsocket(SOCKET s, long cmd, unsigned long *arg)
{
    return ioctl(s, (unsigned long)cmd, arg);
}

static inline int WSAIoctl(SOCKET s, DWORD code, void *in, DWORD inSize, void *out, DWORD outSize, DWORD *ret,
                           void *ov, void *cb)
{
    (void)s, (void)code, (void)in, (void)inSize, (void)out, (void)outSize, (void)ov, (void)cb;
    if (ret)
        *ret = 0;
    return 0;
}

#endif
