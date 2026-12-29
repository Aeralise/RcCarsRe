/* The network game's added sync (modern, not in the original game): the host's seagulls, spiders (and the mods'
 * animals on that class), periscopes, UFOs and lightning to the clients, a client's own hits to the host
 * (src\modern\netsync.c; on when the session's host says so, gmRaceNetGetSync). */
#ifndef NETSYNC_H
#define NETSYNC_H
struct GMNETMSG;
#define NS_CLS_SPDR 0x53504452u     /* 'SPDR' the Spider class's id */
#define NS_CLS_GULL 0x47554c4cu     /* 'GULL' the Seagull class's */
#define NS_CLS_PERI 0x50455249u     /* 'PERI' a periscope (the number: its Stone's) */
#define NS_CLS_UFO  0x55464f24u     /* 'UFO$' a UFO (the number: its index) */
#define NS_CLS_LGHT 0x4c474854u     /* 'LGHT' a lightning strike */
#define NS_MSG_HIT  0x4e21          /* gmp, to an instance on the host: a client's car hit it */
int netSyncOn(void);                /* a network race whose host sends the added sync */
int netSyncHost(void);              /* ... and this machine is the host */
int netSyncClient(void);            /* ... a client: the added things follow the host, no AI of their own */
void netSyncState(unsigned cls, int nmb, const void *data, int len);    /* the host: a part, not guaranteed */
void netSyncEvent(unsigned cls, int nmb, const void *data, int len);    /* the host: a part, guaranteed */
void netSyncHit(unsigned cls, int nmb);                                 /* a client: its own car hit the object */
void netSyncFrame(void);                                                /* race.c: the frame's parts out */
void netSyncMsg(const struct GMNETMSG *m);                              /* gmnet.c: net id 0x21 */
void netSyncMapEnd(void);
#endif
