/* The level objects in the network game (src\net\netobj.c): the "netAnim" component of People ('PEOP'), Dog
 * ('DOG$'), Guard ('GUAM'), the road car with a tower ('RDCR') and Stone ('STON') - RCCARS.exe 0x4a0b00 .. 0x4a0d20,
 * 0x4a4680 (its network part), 0x4ebf70 .. 0x4ec960, 0x4eca40. */
#ifndef NETOBJ_H
#define NETOBJ_H

#include "netanim.h"

struct R3DINST;

typedef int (*NETPACKFN)(struct R3DINST *inst, unsigned char *out, unsigned cap, unsigned *len);
typedef void (*NETUNPACKFN)(const unsigned char *in, unsigned char *out);
typedef void (*NETAPPLYFN)(struct R3DINST *inst, NETRING *r, int i, float dt);
typedef void (*NETNOITEMFN)(struct R3DINST *inst, NETRING *r, float dt);

int netObjHas(struct R3DINST *inst);        /* 0x4a0b00: the object has the component (modes 7 / 8, a rate >= 1) */
int netObjRemote(struct R3DINST *inst);     /* 0x4a0b90: a client's copy (it follows the host) */
int netObjServer(struct R3DINST *inst);     /* 0x4a0bc0: the host's object (it sends) */
int netObjNet(struct R3DINST *inst);        /* 0x4a0bf0 */
int netObjRate(struct R3DINST *inst);       /* 0x4a0d20: sends per second by the session's bpsLevel, -1 none */
void netObjSetOff(struct R3DINST *inst, int off);   /* the host: the component's flag 1 (the object is off) */
int netObjRemoteOff(struct R3DINST *inst);  /* a client: the newest part's flag 1 */
/* (modern CrocoAI, dog.c) the flags byte's bits 1 .. 7 beside "off": the host sets a value 0 .. 127, a client reads
 * the newest part's (0 for every class that never sets it, as the original's) */
void netObjSetExtra(struct R3DINST *inst, int v);
int netObjRemoteExtra(struct R3DINST *inst);
void netObjSetRate(struct R3DINST *inst, int rate); /* 0x4ec0b0 */
NETRING *netObjRing(struct R3DINST *inst);
float netObjLag(struct R3DINST *inst);      /* rebuild only: a client copy's play-out delay behind the host (s) */
int netObjHitRecent(struct R3DINST *inst, unsigned cls, int nmb);  /* the stones' recent hits (under 0.2 s) */
void netObjHitRemember(struct R3DINST *inst, unsigned cls, int nmb);   /* 0x4ed470 */
/* the network part of the game's post procedure 0x4a4680 for a level object (GMP_INIT, GMP_TERM, GMP_TIMER, 0x25b) */
void netObjPost(int msg, void *param, struct R3DINST *inst);
void netObjFrameLog(void);                  /* test aid RCCARSRE_NETOBJLOG: the objects' places on the race clock */

/* the characters' callbacks (People, Dog, Guard) */
int netAnimCharPackInst(struct R3DINST *inst, unsigned char *out, unsigned cap, unsigned *len);    /* 0x4eca40 */
void netAnimCharApply(struct R3DINST *inst, NETRING *r, int i, float dt);                      /* 0x4ec750 */
void netAnimCharLast(struct R3DINST *inst, NETRING *r, float dt);                              /* 0x4ec960 */

#endif
