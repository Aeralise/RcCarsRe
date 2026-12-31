/* The race logic (src\game\racelogic.c, src\game\racemath.c; RCCARS.exe 0x4e96d0 - 0x4ebd90): the checkpoint
 * table, the racer records with laps, placings and the finish, the start timeline and the checkpoint sounds.
 * research\reimpl\race_logic_R6.md has the map. */
#ifndef RACELOGIC_H
#define RACELOGIC_H

struct GMPADDR;
struct MODOBJ;

/* What the race logic reads of a '$CAR' game object. The original reaches these through the object (obj) and its
 * car data cd = *(obj + 0xe8); the rebuild's racers (src\game\racers.c) keep one of these per car. */
typedef struct RACECAR {
    struct GMPADDR *obj;            /* the game object */
    const float *matrix;            /* obj + 0xf8 the instance's matrix */
    const unsigned *flags;          /* obj + 4 the instance's flags (bit 2: a hidden car, e.g. a ghost without a
                                     * recording, racers.c ghostHide) */
    const char *name;               /* obj + 0x14 */
    int type;                       /* cd + 0x50: 0 the player's car, 1 an AI on its path */
    int state;                      /* *(cd + 0x5d3c) + 4 the controller's state: 0 waiting, 1 racing, 2 finished */
    float finishTime;               /* cd + 0x128 an AI car: seconds since its finish (0x4f6c90) */
    float lastPos[3];               /* cd + 0x5d2c */
    float odometer;                 /* cd + 0x5d38 the way driven, not counted while finished */
    int inZone;                     /* cd + 0xe814 inside a `car_reset` volume (0x509800): brake, "low signal" */
    int zoneIndex;                  /* cd + 0xe818 */
    float zoneTime;                 /* cd + 0xe81c seconds inside it */
    int index;                      /* rebuild only: the racer's number (the log) */
    int face;                       /* *(cd + 0x5d3c) + 0x30 the face texture's index (0x4e5cf0): 0 the player,
                                     * an AI its number 1 .. 5 */
    int lowSignal;                  /* modern (the PS2 levels' LowSignalVol): inside a `car_lowsignal` volume, the
                                     * cockpit's "low signal" message only (racelogic.c lowSignalAt) */
} RACECAR;

typedef struct RACERREC {            /* 0x14b1070, 100 bytes each, at most 6; sorted by place every frame */
    RACECAR *car;                   /* +0x00 */
    int state;                      /* +0x04 the controller's state, copied each frame */
    int lap;                        /* +0x08 0 until the first pass of checkpoint 0 */
    float lapDist;                  /* +0x0c the distance in the lap (smoothed) */
    float avgSpeed;                 /* +0x10 m/s (7.0 by default) */
    float raceTime;                 /* +0x14 */
    float lapTime;                  /* +0x18 */
    float gap;                      /* +0x1c seconds to player 0 */
    float total;                    /* +0x20 the total distance; after 0x4ea920 relative to player 0 */
    int place;                      /* +0x24 the index after the sort */
    int finalPlace;                 /* +0x28 -1; the finish order, then the place while finished */
    float bestLap;                  /* +0x2c 2e6: none */
    float smooth;                   /* +0x30 the smoothed total distance */
    int snap;                       /* +0x34 the next progress update jumps */
    int corrState;                  /* +0x38 0 none, 1 in the segment before nextCp, 2 in another one */
    int corrCp, corrEdge;           /* +0x3c / +0x40 */
    float frac;                     /* +0x44 the fraction along the corridor */
    int cpAhead;                    /* +0x48 corridor state 2: the next checkpoint is ahead */
    int nextCp;                     /* +0x4c */
    float toCp;                     /* +0x50 the distance along the track to the next checkpoint */
    float distToCp;                 /* +0x54 the straight distance (0x4eb6c0, view owners only) */
    float minDist;                  /* +0x58 its minimum since the last pass (2e6 after one) */
    int besideDone;                 /* +0x5c cp_beside signalled */
    int remote;                     /* +0x60 network: the values come from the other side */
} RACERREC;

typedef struct RACECP {             /* 0x14acb60, 0x894 bytes each, at most 8 (256 here: racelogic.c RACECP_MAX) */
    float edge[32][17];             /* +0x000 the corridors (0x44 bytes each, see corridorBuild) */
    float pos[3];                   /* +0x880 the MARK cp_N */
    float startDist;                /* +0x88c the distance along the track at the checkpoint */
    int nEdges;                     /* +0x890 */
} RACECP;

/* src\game\racemath.c: the leaf functions (compared with the original by harness\racetest.c) */
int corridorBuild(float *c, const float *a, const float *b, float width, float height, float expand); /* 0x4e9af0 */
int corridorContains(const float *pos, const float *c, float *frac);                    /* 0x4ebcb0 */
void corridorDistance(float cum, float len, float frac, float distAtCp, float *dist, float *toCp);  /* 0x4ebad0 */
int corridorDistanceWrapped(float cum, float len, float frac, float distAtCp, float trackLen, float *dist,
                            float *toCp);                                               /* 0x4ebb00 */
double raceAbsDistance(float trackLen, int lap, float d);                               /* 0x4eb7a0 */
double raceLapDistance(float trackLen, int lap, float d);                               /* 0x4eb7c0 */
float racePointDist(const float *a, const float *b);            /* the distance of 0x4eaa40 / 0x4eb6c0 */
void raceAvgSpeed(RACERREC *r, float trackLen, int mode, int laps, unsigned gameFlags);  /* 0x4eae00 */
int racerCompareMode(const RACERREC *a, const RACERREC *b, int mode);                     /* 0x4eaee0 */
int rectScaleAboutCentre(float *rect, float scale);                                     /* 0x4b13c0 */
double gaugeSpeedKmh(const float *vel);                                                 /* 0x50b570 */
double gaugeSpeedMark(float top, float factor);                                         /* 0x50b8b0 */
int dialSectorA(float ang, const float *rect, const float *centre, float *uv, float *pos, int *n);   /* 0x4b28a0 */
int dialSectorB(float ang, const float *rect, const float *centre, float *uv, float *pos, int *n,
                int flag);                                                              /* 0x4b2ad0 */
void dialNeedleQuad(const float *rect, const float *part, const float *tex, float shift, float ang, int mirror,
                    int screenW, int screenH, float *xy, float *uvOut);                 /* 0x4b2490 (geometry) */

/* src\game\hudmath.c: leaf functions of the markers and the HUD (harness\hudtest.c) */
int cpMarkerAlpha(int cp, int next, float timer, int phase);                            /* 0x52b340 */
unsigned arrowColor(float value);                               /* the colour part of 0x4b10b0 */
void splitDialAngles(float a0, float a1, float b0, float b1, float charge, float chargeMax, float fullA, float speed,
                     float mark, float fullB, float *out);      /* 0x4b3210's arithmetic (split screen dials) */

/* src\game\cpmark.c: the checkpoint markers' address 'A_CP' (0x52a870) */
int cpMarkCreateAddress(void);                                  /* the 'A_CP' part of game event 0xb */
int cpMarkQuery(int cp, int player);                            /* A_CP message 0x25c */

/* src\game\racelogic.c */
int raceLoadCheckpoints(struct MODOBJ *level);                  /* 0x4e96d0 */
void raceClearCheckpoints(void);                                /* 0x4e99a0 */
int raceCpValid(void);                                          /* 0x4e99c0 */
int raceCpCount(void);                                          /* 0x4e99e0 */
float raceTrackLength(void);                                    /* 0x4e99d0 */
int raceCpGet(int i, float *pos, float *startDist);             /* 0x4e9a00 */
int raceCpEdgeCount(int i);                                     /* 0x4e9a70 */
const float *raceCpEdge(int i, int e);                          /* 0x4e9aa0 */
int raceRacersInit(void);                                       /* 0x4e9e50 */
RACERREC *raceFindRacer(const RACECAR *car);                     /* 0x4eaf50 */
RACERREC *raceRecords(int *n);      /* the records 0x14b1070 and their count (the network's table, netcar.c) */
void raceSetLap(const RACECAR *car, int lap);                   /* 0x4e9ff0 */
int raceGetRacer(const RACECAR *car, int *place, float *total, float *lapTime, float *bestLap, int *lap); /* 0x4ea290 */
void raceSnapProgress(const RACECAR *car);                      /* 0x4e9fd0 */
/* rebuild only (Discord): player 0's lap / place / finish place / state, the records, the race generation, the
 * seconds since GO (-1 before) */
int racePlayerStatus(int *lap, int *place, int *finalPlace, int *state, int *count, int *gen, float *elapsed);
int raceLastCheckpoint(const RACECAR *car);                     /* 0x4ea030 */
int raceDoneShare(const RACECAR *car, float *share);            /* 0x4ea0a0 the split screen's bar (mode 9) */
double raceLagShare(void);                                      /* 0x4ea170 the split screen's bar (mode 10) */
int raceFrameUpdate(float dt);                                  /* 0x4ea440 */
void raceSetStartTime(void);                                    /* 0x4e9fc0 */
float raceClock(void);                                          /* 0x4a0e90 */
void raceClockReset(void);                                      /* 0x4a0e20 */
void raceClockAdvance(float dt);                                /* 0x4a0ec0 */
int racePlayerFinished(int player);                             /* 0x4a5310 */
void raceOnFinish(RACECAR *car);                                /* 0x4a5210 (interim) */
int raceDevFinishAi(void);          /* rebuild only (test aid RCCARSRE_PARKTEST): the AI cars finish now */
int raceModeFinishAll(void);         /* rebuild only (modern game modes): every racer finishes now */
int raceDevFinish(int win);         /* rebuild only (developer mode `finish` / `win`): player 0 finishes now */
void raceScriptRaceAgain(void);     /* 0x4a3c90 0x27e: the script RaceAgain, the particles killed */

/* the level scripts (src\game\glex.c: GLEX 0x4e0a80, its messages passed by race.c / mapevent.c / cockpit.c) */
int glexStart(const char *name);                                /* 0x4e0f30 */
int glexStop(void);                                             /* 0x4e0ff0 */
int raceScriptStart(void);                                      /* 0x4e0f30 with the map's entry (mapEvent 3) */
void raceScriptMsg(int msg);                                    /* GLEX 0x6b / 0x6d / 0x6c */
void raceScriptSynced(void);                                    /* GLEX 0x3f7: `Block Syncronize` passes */
void raceScriptRendered(void);                                  /* GLEX 0x68: the block flag GMP_RENDER */
void raceScriptFrame(float dt);                                 /* GLEX message 3 */
int raceScriptRunning(void);                                    /* 0x149a708 & 1 */

/* the results screen (src\game\raceresults.c; page 0x4c45f0) */
void resultsFeed(int n, const RACERREC *tab);                   /* 0x4c48a0 -> 0x4c48e0 (the rows) */
int resultsShow(void);                                          /* the script's ShowTable */
int resultsShowing(void);                                       /* rebuild only (Discord): the page is up */
int resultsLapRecord(void);                                     /* 0x4c5660 the profile's best lap */
void resultsRecordProfile(void);                                /* 0x4c57c0 the profile after the race, saved */
extern int g_champion;                                          /* 0x14a43c8 the championship won */

/* the checkpoint sounds ('A_CP', 0x52a870) */
void raceCpSoundsCreate(void);                                  /* 0x52ac60 */
void raceCpSoundsFree(void);                                    /* 0x52acb0 */
void raceCpSound(int msg);                                      /* messages 0x25d / 0x25e / 0x25f / 0x27c */
void raceStartSound(void);                                      /* 0x52a810 */

/* src\game\cockpit.c: the cockpit widget '&CCK' 0x2714 (0x4af170) */
int cockpitCreate(void);                                        /* the '&CCK' 0x2714 part of 0x4a5f60 */
void cockpitDestroy(void);
extern struct GMPADDR *g_cockpit;
void cockpitMessage(int sel, int msg, float time, float linger, int pop);   /* 0x4afcc0 */
void cockpitLapBanner(int sel, float lapTime);                  /* 0x4afc70 */
void cockpitFadeStart(void);                                    /* 0x4afc60 */
void cockpitFeedView(const RACERREC *r, int view);               /* 0x4afe50 */
float cockpitHudTime(int view);     /* rebuild only (modern Lua rc.race().time): the top timer's value (0x4afed0) */
void cockpitSetWrongWay(int view, int on);                      /* 0x4afec0 */
void cockpitFeedList(int n, const RACERREC *tab);                /* 0x4afd60 */
void gmrPanelFrame(const float *rect, int kind, unsigned color, int mode);     /* 0x4acc30 (cockpit.c) */
extern int g_gmrPanelFit;           /* rebuild only (GaugeFix): set before a gmrPanelFrame call, cleared by it */

/* the gauges widget '&CCK' 0x2715 (0x4b1720; src\game\cockpit.c) */
int dialsCreate(void);                                          /* the '&CCK' 0x2715 part of 0x4a5f60 */
void dialsDestroy(void);
extern struct GMPADDR *g_dials;                                 /* 0x149afbc */
void dialsFeed(int view, float speed, float mark, float charge, float chargeMax);   /* 0x4b2130 */

/* the map widget '&MPR' 0x2716 (0x4b77e0; src\game\maprace.c) */
int mapRacerCreate(void);                                       /* the '&MPR' 0x2716 part of 0x4a5f60 */
void mapRacerDestroy(void);
extern struct GMPADDR *g_mapRacer;                              /* 0x149afcc */
extern struct GMPADDR *g_mapRacer2;                             /* 0x149afd0 '&MPR' 0x2717 (split screen) */

/* the direction arrow / wrong way records (0x14acb08) */
int raceArrowReset(int view);                                   /* 0x4e8fc0 */
int raceArrowGet(int view, float *angle, float *zero, float *value, float *scale, int *show);   /* 0x4e9650 */
void dialsOvertaking(int flags, float strength);                /* 0x4b2100 (cockpit.c) */
int cockpitSwitch(const char *name);    /* the config value Cockpit / name (DirectArrow, ShowList, ShowMap) */

/* the `car_reset` volumes (0x5096e0 / 0x481cd0; src\game\racelogic.c) */
void resetZonesLoad(void);                                      /* 0x5096e0 */
int resetZoneAt(const float *pos);                              /* 0x481cd0 over them: the index, -1 none */
float resetZoneFilterTime(int i);                               /* 0x14ee6bc */
/* modern (not in the original; 2026-12-04, the PS2 tracks' tunnels): the level's EVOLs named car_lowsignal*
 * (ps2level2sb.py from the PS2's LowSignalVol): 1 when the point is inside one */
int lowSignalAt(const float *pos);

#endif
