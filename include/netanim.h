/* The network objects' component ("netAnim", RCCARS.exe 0x4ebf70 .. 0x4ed770): the host's state of a level object
 * goes to the clients in the GSRV bundle (net id 4) as a 5-byte header {f32 the object's clock, u8 flags} and the
 * class's payload; a client keeps the parts in a ring of 50 and plays them out on a clock of its own.
 * Pure parts (src\net\netanim.c, bit-exact in harness\nettest.c): the ring, its clock, the characters' and the
 * stones' payloads. The component and its hooks: src\net\netobj.c. */
#ifndef NETANIM_H
#define NETANIM_H

#define NETRING_ITEMS 50

typedef struct NETRING {            /* 0x4ec340: 0x6f dwords (the original's offsets; 32-bit layout) */
    int active;                     /* +0x00 a part came since the last tick */
    float clock;                    /* +0x04 the play-out clock */
    unsigned flags;                 /* +0x08 the newest part's header flags (bit 0: the object is off) */
    int count;                      /* +0x0c */
    int itemSize;                   /* +0x10 header (5) + the unpacked payload */
    int rawSize;                    /* +0x14 header + the payload as sent (a class without an unpacker) */
    unsigned char *buf;             /* +0x18 NETRING_ITEMS items */
    int delayItems;                 /* +0x1c the clock follows the item this many before the newest (0 .. 9) */
    float delayTime;                /* +0x20 added to that item's time (-1 .. 1) */
    float corr[13];                 /* +0x24 (STON: the correction left to apply, 0x4ed120 / 0x4ed160) */
    unsigned char pad58[0xec - 0x58];
    int mark;                       /* +0xec (STON: 0x89 = markState holds the state shown at markTime, 0x4ecca0) */
    float markTime;                 /* +0xf0 */
    float markState[13];            /* +0xf4 */
    unsigned char pad128[0x1bc - 0x128];
} NETRING;

/* the ring (0x4ec400 .. 0x4ec710) */
unsigned char *netRingAt(NETRING *r, int i);                            /* 0x4ec400 */
unsigned char *netRingData(NETRING *r, int i);                          /* 0x4ec420 (the item past its header) */
float netRingFrac(NETRING *r, int i, float t);                          /* 0x4ec450 */
void netRingAdd(NETRING *r, const unsigned char *item);                 /* 0x4ec4f0 */
void netRingClock(NETRING *r, float dt, float *out, float maxErr);      /* 0x4ec5b0 */
int netRingCurrent(NETRING *r, int *index);                             /* 0x4ec6d0 */
int netRingFind(NETRING *r, float t);                                   /* 0x4ec710 */

/* the characters' payload (People, Dog, Guard): {pos[3], quat[4], sequence, its time} <-> 14 bytes */
void netAnimCharPack(const float *in, unsigned char *out);              /* 0x4ecb10 */
void netAnimCharUnpack(const unsigned char *in, float *out);            /* 0x4ec9b0 */
int netAnimCharInterp(NETRING *r, int i, const float *a, const float *b, float *out);  /* 0x4ec7d0 */
/* the stones' payload: {pos[3], quat[4], P[3], L[3]} <-> 36 bytes */
void netAnimStonePack(const float *in, unsigned char *out);             /* 0x4ed770 */
void netAnimStoneUnpack(const unsigned char *in, float *out);           /* 0x4ed5f0 */

#endif
