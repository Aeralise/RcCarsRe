/* The RoadCar class ('RDCR' 0x5167c0, src\game\roadcar.c): the traffic of beach_2, beach_3, beach_4 and urban_1, and
 * the recorded paths it drives (the ".gpf" profiles 0x472d40 - 0x472f70; their leaves are in src\game\lvlmath.c and
 * the bit-exact harness, harness\npctest.c). */
#ifndef ROADCAR_H
#define ROADCAR_H

struct GMPADDR;

/* a key of a recorded path: its time and the index of its record in the floats */
typedef struct GPFKEY {
    float time;                     /* +0x00 */
    int index;                      /* +0x04 the first float of the record (records of `channels` floats) */
} GPFKEY;

/* a recorded path (0x472f70; 0x28 bytes in the 32-bit original, the same offsets there). The file: a 0x28-byte
 * header (word 0x101, the owner's name in 18 bytes ("ROADCAR"), +0x14 0, +0x18 the keys, +0x1c the channels,
 * +0x20 the floats, +0x24 the end time), the floats, then the keys. The road cars copy the record (their data
 * + 0x10) and share the arrays. */
typedef struct GPF {
    int stopped;                    /* +0x00 0 after the load (0x472d70 / 0x472db0 do nothing while it is set) */
    int channels;                   /* +0x04 floats per record (8 for the road cars: position, direction, steer,
                                     * pitch) */
    int cursor;                     /* +0x08 the key at or before the time */
    int nKeys;                      /* +0x0c */
    GPFKEY *keys;                   /* +0x10 */
    int unk14;                      /* +0x14 (not set by the load) */
    int nFloats;                    /* +0x18 */
    float *data;                    /* +0x1c */
    float time;                     /* +0x20 */
    float end;                      /* +0x24 */
} GPF;

#ifdef _M_IX86
typedef char gpf_layout_check[sizeof(GPF) == 0x28 ? 1 : -1];
#endif

/* lvlmath.c (bit-exact) */
int gpfSetTime(GPF *p, float t);                            /* 0x472d70 */
int gpfRunning(GPF *p, int reset);                          /* 0x472d40 */
int gpfEval(GPF *p, int channels, float *out, float dt);    /* 0x472db0 */

/* roadcar.c */
GPF *gpfLoad(const char *path, const char *owner);          /* 0x472f70 */
void gpfFree(GPF *p);                                       /* 0x472f30 */
int roadcarProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);   /* 0x5167c0 */
int roadcarCollRegister(void);      /* the RoadCar's part of 0x534e70 (its class, car-RDCR, STON-RDCR) */
struct R3DINST;
int roadcarHideHelpers(struct R3DINST *inst);   /* (modern, the model viewer) the hidden helper boxes of 0x517ab0 */
int roadcarSetSound(const char *name, int on);  /* (modern, Lua API 1.14 rc.roadcarSound) 0: no such road car */
int roadcarState(const char *name, int *driving);   /* (modern, Lua API 1.14 rc.object) 0: not a road car */
/* the network: the tower's component (src\net\netobj.c) */
struct NETRING;
int roadcarIsWheel(const struct R3DINST *inst, const struct R3DOBJ *o);    /* (native renderer, Snow3D) a part of a wheel */
int roadcarHasTower(struct R3DINST *inst);                                              /* data + 0x334 */
int roadcarNetPack(struct R3DINST *inst, unsigned char *out, unsigned cap, unsigned *len);   /* 0x517f30 */
void roadcarNetApply(struct R3DINST *inst, struct NETRING *r, int i, float dt);        /* 0x517f80 */
const char *roadcarNetLogState(struct R3DINST *inst);   /* (rebuild only, the test aid RCCARSRE_NETOBJLOG) */
/* (modern Night) road car i's lit head lights (places) and its forward axis: their count, 0 none, -1 past the slots */
int roadcarLamps(int i, float pos[2][3], float fwd[3]);
/* (modern, night.c: the traffic's lamps) a driving, drawn road car: 1; 0 idle or not drawn, -1 past the slots */
typedef struct ROADCARSTATE {
    const struct R3DINST *inst;
    const char *model;              /* the class's model it is built on: Truck, Trailer, Hammer, Btr */
    const char *proto;              /* its own model's name (a mod's: Hammer_<x>) */
    int lit;                        /* its head lights are on (a `roadcar_*` volume, a weather with lamps) */
    int nodes;                      /* its model has head light nodes (roadcarLamps) */
    int braking;
    float box[6];                   /* the model in the instance's axes: min, max (z forward) */
} ROADCARSTATE;
int roadcarState2(int i, ROADCARSTATE *st);

#endif
