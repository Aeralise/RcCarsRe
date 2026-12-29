/* The player profiles (src\game\players.c): Players\*.scp, read at _GM_INIT_CLASSES_USER (game event 0xe). */
#ifndef PLAYERS_H
#define PLAYERS_H

#include "csi.h"

typedef struct PLAYERCAR {          /* 0x14 bytes, chunk 0x3230 */
    int owned;                      /* +0x00 chunk 0x31 */
    int value[4];                   /* +0x04 chunks 0x3032 .. 0x3035 */
} PLAYERCAR;

typedef struct RACEREC {            /* 0x2c bytes, chunks 0x270 / 0x279 / 0x3271 */
    float time;                     /* +0x00 0x5072 (1e6 = none) */
    int value1;                     /* +0x04 0x3073 (read and written as a dword: 0x4e8e6d, 0x4e8d3a) */
    int unk08;
    int value3;                     /* +0x0c 0x3074 */
    int value4;                     /* +0x10 0x3075 */
    int value5;                     /* +0x14 0x3076 */
    int unk18;
    unsigned short a[4];            /* +0x1c 0x2477 */
    unsigned short b[4];            /* +0x24 0x2478 */
} RACEREC;

typedef struct PLAYERTRACK {        /* 0x3d8 bytes, chunk 0x3240 */
    RACEREC best;                   /* +0x000 0x270 (0x5042 its time): the best lap (0x4c5660) */
    RACEREC bestLap;                /* +0x02c 0x279: in the championship the best prize, as a float (0x4c57c0;
                                     * 2e6 none) - the name is older than that finding */
    RACEREC races[20];              /* +0x058 0x3271 / 0x5443 (the times): the best race by its lap count
                                     * (races[laps], 0x4c57c0) */
    float total;                    /* +0x3c8 0x5044 */
    int races_;                     /* +0x3cc 0x3045 (a dword: 0x4e8acd stores the read value as it is) */
    int place;                      /* +0x3d0 0x3046 (a dword, 0x7fffffff none) */
    float value;                    /* +0x3d4 0x5047 */
} PLAYERTRACK;

typedef struct PLAYER {             /* 0x27f8 bytes */
    char name[0x10];                /* +0x0000 0x4021 */
    char path[0x104];               /* +0x0010 the .scp */
    csiPICTURE *face;               /* +0x0114 0x1422 header, 0x1423 pixels */
    float time;                     /* +0x0118 0x5024 */
    int points;                     /* +0x011c 0x3025 */
    int score;                      /* +0x0120 0x3026 */
    float value124;                 /* +0x0124 0x5027 */
    PLAYERCAR cars[3];              /* +0x0128 */
    PLAYERTRACK tracks[10];         /* +0x0164 */
    int track;                      /* +0x27d4 0x3050 */
    int car;                        /* +0x27d8 0x3051 */
    int laps;                       /* +0x27dc 0x3052 */
    int value27e0;                  /* +0x27e0 0x3053 */
    int value27e4;                  /* +0x27e4 0x3061 */
    char name2[0x10];               /* +0x27e8 0x4060 */
} PLAYER;

int plrLoadAll(void);                       /* 0x4e75c0 */
void plrFreeAll(void);                      /* 0x4e7850 */
PLAYER *plrFind(const char *name);          /* 0x4e8560 */
PLAYER *plrGet(int index);                  /* 0x4e8540 the index-th profile (0x14acab0), NULL past the end */
int plrCount(void);                         /* 0x14acb00 */
PLAYER *plrCreate(const char *name, csiPICTURE *face);  /* 0x4e7dd0 (not written yet) */
int plrDelete(const char *name);            /* 0x4e83c0 */
int plrInitNew(PLAYER *p);                  /* 0x4e8490 the starting cash, score, cars and track */
csiPICTURE *plrDefaultFace(void);           /* 0x4e5ae0(1): a copy of the default system face */

/* plrfile.c: the .scp file */
PLAYER *plrLoadFile(const char *path);      /* 0x4e78b0 */
int plrSaveFile(const char *path, PLAYER *p);   /* 0x4e7fe0 (path NULL: the profile's own) */
void plrCarClear(PLAYERCAR *car, int owned);    /* 0x4e8c40 */
void plrTrackClear(PLAYERTRACK *t, int times);  /* 0x4e8c70 */
void plrSetCurrent(PLAYER *p);              /* 0x4e85b0 */
PLAYER *plrGetCurrent(void);                /* 0x4e8600 */
const char *plrRankName(const PLAYER *p);   /* 0x4e8740 */
int plrSave(PLAYER *p);                     /* 0x4e7fe0 */

/* the game system's current choices (0x4a4d40 - 0x4a4db0) */
void gsSetCar(int car);                     /* 0x4a4d40 */
int gsGetCar(void);                         /* 0x4a4d50 */
void gsSetTrack(int track);                 /* 0x4a4d60 */
int gsGetTrack(void);                       /* 0x4a4d70 */
void gsSetValue(int v);                     /* 0x4a4d80 */
int gsGetValue(void);                       /* 0x4a4d90 */
void gsSetMode(int mode);                   /* 0x4a4da0 */
int gsGetMode(void);                        /* 0x4a4db0 */
int gsGetLaps(void);                        /* 0x4a4cd0 */
void gsSetLaps(int laps);                   /* 0x4a4cc0 */

/* the split screen's two players (config TwoPlayers: car1 / 2, boost, reson, tires, skin 1 / 2, lagType, fixedNLaps,
 * lagMetre) */
int gs2Load(void);                          /* 0x4a4e50 */
int gs2Save(void);                          /* 0x4a4f40 */
int gs2SetCar(int player, int car);         /* 0x4a5040 */
int gs2GetCar(int player);                  /* 0x4a5070 */
int gs2SetPart(int player, int k, int v);   /* 0x4a5090 (k: 0 booster, 1 resonator, 2 tires, 3 skin) */
int gs2GetPart(int player, int k);          /* 0x4a50d0 */
int gs2GetRaceType(int *value);             /* 0x4a5100 (2 fixed laps: fixedNLaps; else lagMetre) */
int gs2SetRaceType(int type, int value);    /* 0x4a5170 */

#endif
