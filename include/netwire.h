/* The pure wire-format and play-out functions of the network game (src\net\netwire.c), compared with the original
 * by harness\nettest.c: the GM_NET message header (0x4926d0 / 0x492750 / 0x492780 / 0x4927d0), the 35-byte car
 * state (0x4f4d90 / 0x4f4ee0), a network car's sample ring and play-out helpers (0x4f3ec0, 0x4f44e0, 0x4f48d0,
 * 0x4f4a20, 0x4f47b0, 0x4f4530) and the race table (0x4ebdd0 / 0x4ebde0 / 0x4ebe90). */
#ifndef NETWIRE_H
#define NETWIRE_H

#include <stddef.h>

typedef struct NETSAMPLE {          /* 0x8c bytes: a car state as 0x4f4ee0 unpacks it */
    unsigned char events;           /* +0x00 the event bits of 0x502c70 */
    unsigned char pad01[3];
    float state[32];                /* +0x04 the 32 floats of 0x4f52f0 (position, rotation, momenta, wheels, steer) */
    unsigned short lapDist;         /* +0x84 the racer's lap distance, 16 bits over [-1000, 1000] (0x4ea3d0) */
    unsigned char lapState;         /* +0x86 bits 0-1 the racer's state, bits 2-5 its lap */
    unsigned char pad87;
    float clock;                    /* +0x88 the sender's car clock (car data + 0x7e4) */
} NETSAMPLE;

typedef struct NETCAR {             /* car data + 0x7e0 .. + 0x3fb8: a car's network block */
    int fresh;                      /* +0x0000 (car + 0x7e0) a sample came this frame (cleared by 0x4f6fa0) */
    float clock;                    /* +0x0004 (+ 0x7e4) the car's network clock, seconds */
    int unk08;
    float sendTime;                 /* +0x000c (+ 0x7ec) the send rate's timer */
    float sendPeriod;               /* +0x0010 (+ 0x7f0) 1 / the rate of 0x572004 */
    int unk14;
    int left;                       /* +0x0018 (+ 0x7f8) its player left: the car stands (0x3ed) */
    unsigned char lastEvents;       /* +0x001c (+ 0x7fc) the event byte last sent */
    unsigned char pad1d[3];
    int nPlayed;                    /* +0x0020 (+ 0x800) */
    NETSAMPLE played[50];           /* +0x0024 (+ 0x804) the state last played out (only [0] is used) */
    float corr[32];                 /* +0x1b7c (+ 0x235c) the correction blended out over time */
    int unk1bfc;
    int nSamples;                   /* +0x1c00 (+ 0x23e0) */
    NETSAMPLE samples[50];          /* +0x1c04 (+ 0x23e4) the received states, ordered by their clocks */
    int nContacts;                  /* +0x375c the contacts taken (0x4f5050 / 0x4f5100) */
    float contactAge[10];           /* +0x3760 */
    int contactWith[10][2];         /* +0x3788 the other object's class and number */
} NETCAR;

#ifdef _M_IX86
typedef char netwire_check[offsetof(NETSAMPLE, lapDist) == 0x84 && sizeof(NETSAMPLE) == 0x8c &&
                           offsetof(NETCAR, played) == 0x24 && offsetof(NETCAR, corr) == 0x1b7c &&
                           offsetof(NETCAR, nSamples) == 0x1c00 && offsetof(NETCAR, samples) == 0x1c04 &&
                           offsetof(NETCAR, nContacts) == 0x375c && offsetof(NETCAR, contactWith) == 0x3788 ? 1 : -1];
#endif

typedef struct RACETAB {            /* 0x14b1018: the race table GSRV sends (0x4ebdd0 / 0x4ebde0) */
    int count;                      /* +0x00 racers */
    int used;                       /* +0x04 bytes */
    int size;                       /* +0x08 bytes (the reader's end) */
    unsigned char data[0x42];       /* +0x0c up to 6 x 11 bytes */
} RACETAB;

typedef struct RACETABROW {         /* 0x4ebe90's output, 5 dwords per racer */
    int car;                        /* the car's '$CAR' number (3 bits) */
    int state;                      /* the racer's state (2 bits) */
    unsigned timeA;                 /* racer + 0x14 (the bits of a float; the default when not sent) */
    float gap;                      /* racer + 0x1c, 16 bits over [-600, 600] */
    unsigned timeB;                 /* racer + 0x10 (0 when not sent) */
} RACETABROW;

/* the GM_NET message (0x4926d0 .. 0x4927d0): [0x10][net id][payload] */
int netMsgBuild(unsigned char *out, int cap, unsigned char netId, const void *data, int size);   /* 0x4926d0 */
int netMsgKind(const unsigned char *msg, int size);                                     /* 0x492750 */
unsigned netMsgId(const unsigned char *msg, int size);                                  /* 0x492780 */
const unsigned char *netMsgPayload(const unsigned char *msg, int size, int *payload);   /* 0x4927d0 */

/* the car state */
void netCarPack(const NETSAMPLE *in, unsigned char *out);                               /* 0x4f4d90 (35 bytes) */
void netCarUnpack(const unsigned char *in, NETSAMPLE *out);                             /* 0x4f4ee0 */
void netCarRingAdd(int *n, NETSAMPLE *ring, const NETSAMPLE *s);                         /* 0x4f3ec0 */
int netCarFind(int n, const NETSAMPLE *ring, float t);                                  /* 0x4f44e0 */
int netCarJumped(const NETSAMPLE *a, const NETSAMPLE *b);                               /* 0x4f4a20 */
int netCarInterp(const NETCAR *c, int i, float t, float *out);                          /* 0x4f48d0 */
void netCarResync(NETCAR *c, int k);                                                    /* 0x4f47b0 */
void netCarDecay(NETCAR *c, float dt);                                                  /* 0x4f4530 */

/* modern (server features): a vote's result over its eligible voters: 1 passed (yes > half), -1 failed (no >= half),
 * 0 still open */
int netVoteResult(int eligible, int yes, int no);

/* the race table */
void raceTabClear(RACETAB *t);                                                          /* 0x4ebdd0 */
void raceTabAdd(RACETAB *t, const void *racer, int kind, int carNumber);                /* 0x4ebde0 */
int raceTabRead(RACETAB *t, RACETABROW *rows, unsigned defTime);                        /* 0x4ebe90 */

#endif
