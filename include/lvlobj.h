/* The level's game objects (src\game\lvlobj.c: the classes Stone / People / Seagull / Crab of 0x4a37a0; Seagull
 * and Crab still interim handlers), the People class (src\game\people.c), their leaf functions
 * (src\game\lvlmath.c, in the bit-exact harness) and the environment's tyre marks (src\game\envfx.c, 0x52b610). */
#ifndef LVLOBJ_H
#define LVLOBJ_H

#include "r3dobj.h"

struct GMPADDR;
struct R3DINST;

/* lvlmath.c */
int traceColors(R3DOBJ *obj, void *param);                          /* 0x52b6b0 */
int instXZBeyond(const float *instMatrix, const float *camMatrix, float range);    /* 0x4487f0 */
void peopleRanges(int qual, float *range, float *farRange, float *range2, float *farRange2);   /* 0x510230 */

/* envfx.c */
void envTraceInit(void);                                            /* 0x52b610 */

/* lvlobj.c */
int lvlObjRegisterClasses(void);                                    /* the part of 0x4a37a0 */
int lvlObjPost(int msg, struct GMPADDR *self, struct R3DINST *inst, int result);   /* the objects' part of 0x4a4680 */

/* the NPC classes' sequence tables (People 0x14ee788 .., Seagull 0x14eeb74 .., Crab 0x14eed90 ..): the class's
 * logical sequences against the model's sequence indices, how each is played and which changes are allowed */
#define NPC_MAXSEQ 16               /* (rebuild only: the room of the tables) */

typedef struct NPCPLAY {            /* 0x10 bytes */
    char mode;                      /* +0x00 0 loop, 1 once (instAdvance) */
    char dir;                       /* +0x01 1 forward, 2 backward */
    int next;                       /* +0x08 the logical sequence after a once-played one (-1 none) */
    float nextStart;                /* +0x0c where this sequence starts when it is changed to */
} NPCPLAY;

typedef struct NPCSEQTAB {
    int n;                          /* logical sequences */
    int seqIndex[NPC_MAXSEQ];       /* by logical: the model's sequence (-1 missing) */
    int logical[NPC_MAXSEQ];        /* by the model's sequence: the logical one */
    NPCPLAY play[NPC_MAXSEQ];
    signed char trans[NPC_MAXSEQ * NPC_MAXSEQ];     /* [cur * n + wanted], negative: not allowed */
} NPCSEQTAB;

/* people.c */
void npcAnimate(struct R3DINST *inst, const NPCSEQTAB *t, int want, float dt, float *over);    /* 0x50f6e0 .. */
void npcSeqLookup(struct R3DINST *inst, NPCSEQTAB *t, const char *const *names);
void npcSeqDefaults(NPCSEQTAB *t);
int peopleProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);  /* 0x50ff10 */
int peopleCollRegister(void);       /* the People's part of 0x534e70 */
struct COLLOBJ;
struct MODOBJ;
void carKick(struct COLLOBJ *car, const float *from, float along, float up);       /* 0x4f3790 -> 0x4f35e0 */
void carKickRemote(struct COLLOBJ *car, const float *from, float along, float up); /* 0x4f34e0 (people.c) */
void peopleTurnTo(struct R3DINST *inst, const struct COLLOBJ *car, float rate, float dt);  /* 0x510bb0 (also the
                                                                                     * Guard's) */
int npcScriptString(struct MODOBJ *inst, const char *section, const char *key, char *out, int size);
                                    /* interim for 0x448f40 / 0x449000 on the INST's own script */

/* npcwatch.c: what the Seagull and the Crab ask of the cars and the level */
struct VOLUME;
struct NPCGROUND;
struct COLLOBJ;
typedef struct NPCWATCH NPCWATCH;   /* 0x188 bytes in the original (0x535890) */
int npcCarInVolume(const struct VOLUME *v);                                         /* 0x5359b0 */
int npcGroundRay(const float *pos, float len, struct NPCGROUND *out);               /* 0x5124a0 */
NPCWATCH *npcWatchCreate(struct R3DINST *owner, const struct VOLUME *a, float t1, float t2, const struct VOLUME *b,
                         int maxCount, float angle);                                /* 0x535890 */
void npcWatchSetVolumes(NPCWATCH *w, const struct VOLUME *a, const struct VOLUME *b);  /* 0x535900 */
void npcWatchFree(NPCWATCH *w);                                                     /* 0x535930 */
struct COLLOBJ *npcWatchCar(const NPCWATCH *w);                                     /* 0x535940 */
int npcWatchInB(const NPCWATCH *w, const struct COLLOBJ *car);                      /* 0x535a30 */
int npcWatchStep(NPCWATCH *w, int noVolumeTest, float dt);                          /* 0x535950 */

/* seagull.c, crab.c */
int seagullProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);     /* 0x5124d0 */
int crabProc(int msg, struct GMPADDR *from, void *param, void *user, struct GMPADDR *self);        /* 0x5139f0 */
int crabCollRegister(void);         /* the Crab's part of 0x534e70 */

#endif
