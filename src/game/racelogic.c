/* The race logic (RCCARS.exe 0x4e96d0 - 0x4ebd90, map: research\reimpl\race_logic_R6.md):
 *  - the checkpoint table of the level's folder `Checkpoints` (0x4e96d0 with 0x4e9d90 / 0x4e9af0; getters 0x4e99a0 -
 *    0x4e9aa0): MARKs cp_1 .. cp_8, each with the sub-marks cp_N_1 .. cp_N_32 of its corridors to the next one;
 *  - the racer records (0x4e9e50, 100 bytes each) and their frame (0x4ea440): the checkpoint pass (0x4eaa40), laps
 *    and the finish (0x4eab90 / 0x4eac40), best lap (0x4eb420), the progress along the track (0x4eb7e0 / 0x4ebba0),
 *    average speed, gaps (0x4ea920), the placing order (qsort with 0x4eaee0), the view's HUD feed (0x4eb370) with
 *    cp_beside (0x4eb6c0);
 *  - the race clock (0x4a0e90 / 0x4a0ec0 / 0x4a0e20) and the start time (0x4e9fc0);
 *  - the checkpoint sounds of 'A_CP' (0x52a870, 0x52a810, 0x52ac60 / 0x52acb0);
 *  - the direction arrow's record with the wrong-way timer (0x4e8fc0 / 0x4e9040 / 0x4e9070) and the gauges' feed
 *    (0x4b2130) in the view's HUD feed;
 *  - the `car_reset` volumes' table (0x5096e0, 0x481cd0; the cars' side 0x509800 is in racers.c).
 *
 * Interim (not the original's code path, or left out):
 *  - (the script interpreter GLEX, 0x4e0a80 / 0x4e11f0 / 0x4e1d90, is src\game\glex.c; the finish script's choice
 *    0x4a5210 and RaceAgain's start stay here);
 *  - the sound messages of 'A_CP' are the function raceCpSound here, called directly (the address itself, with
 *    the checkpoint markers 0x52ad30, is src\game\cpmark.c);
 *  - the race clock is advanced by the 'RACE' address's frame, not by GSYS (0x4a3c90), and reset with the racer
 *    table (the original: 0x4a0e20 from GSYS);
 *  - (the profile's best lap record 0x4c5660 is resultsLapRecord in raceresults.c, the network's race table 0x4ea630
 *    netRaceTable in netcar.c, the mode 10 lag test 0x4eacf0 raceLagTest here; the chat lines "finished lap" /
 *    "finished the race" go through src\game\chat.c);
 *  - the `car_reset` volumes are picked from the level's model tree, not from the level volume list 0x148167c
 *    (0x481970 / 0x481df0: src\game\volreg.c); the volume's script is read by the interim ini reader
 *    (iniOpenText) instead of 0x437910 / scrpConvert;
 *  - the sort is the C runtime's qsort of this build (the original: its own CRT's 0x54645f); the comparator never
 *    returns 0, so two cars with the same total distance may come out in another order than in the original.
 * Rebuild only: the log lines "RACE: ..." for checkpoints, laps, placing changes and the finish. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mod.h"
#include "snd.h"
#include "players.h"
#include "gmload.h"
#include "gmview.h"
#include "follow.h"
#include "geom.h"
#include "r3d_camera.h"
#include "racers.h"
#include "racelogic.h"
#include "gmnet.h"
#include "netcar.h"
#include "gmrdlg.h"
#include "part.h"
#include "chat.h"
#include "devmode.h"
#include "luamod.h"
#include "luamode.h"
#include "gmrovl.h"

static void resetZonesClear(void);
double angleApproach(float cur, float target, float step);     /* 0x40c580 (src\math\scalar.c) */
void angleWrap180InPlace(float *a);                             /* 0x40c6b0 */

/* ---- the checkpoint table ---- */

/* (the original's table has 8 places; modern, 2026-11-20, the user: "bármenyi checkpoint lehet" - an added track may
 * have up to RACECP_MAX (256, 0.5 MB): the indices are ints everywhere, the game's own levels have 4 .. 5) */
#define RACECP_MAX 256
static RACECP s_cp[RACECP_MAX];     /* 0x14acb60 (8 there) */
static int s_cpCount;               /* 0x14b1000 */
static int s_cpValid;               /* 0x14b1004 */
static float s_trackLen;            /* 0x14b1008 */
static float s_defWidth, s_defHeight, s_defExpand;     /* 0x14b100c / 0x14b1010 / 0x14b1014 */

/* a MARK's position (object + 0x90: the TRS block's position of the TRS kinds) */
static const float *markPos(const MODOBJ *o)
{
    return ((const MODINST *)o)->trs.pos;
}

/* @ 0x4e9d90  an object's keys `width`, `height`, `expand`, else the defaults given */
static void raceReadMarkProps(const MODOBJ *o, float *width, float *height, float *expand, float dw, float dh,
                              float de)
{
    const char *v;
    int found;
    *width = dw;
    *height = dh;
    *expand = de;
    v = modFindKey(o, "width", &found);
    if (found)
        *width = (float)atof(v);
    v = modFindKey(o, "height", &found);
    if (found)
        *height = (float)atof(v);
    v = modFindKey(o, "expand", &found);
    if (found)
        *expand = (float)atof(v);
}

/* @ 0x4e9af0  the corridor from mark a to mark b (the sizes: a's keys, else the folder's) */
static int raceBuildCorridor(float *c, const MODOBJ *a, const MODOBJ *b)
{
    float w, h, e;
    if (!c || !a || !b)
        return 0;
    raceReadMarkProps(a, &w, &h, &e, s_defWidth, s_defHeight, s_defExpand);
    return corridorBuild(c, markPos(a), markPos(b), w, h, e);
}

/* @ 0x4e99a0 */
void raceClearCheckpoints(void)
{
    s_cpCount = 0;
    s_cpValid = 0;
    s_trackLen = 0.0f;
    resetZonesClear();                  /* (rebuild only: the `car_reset` list points into the map's objects) */
}

/* @ 0x4e96d0  the table from the level: cp_1, cp_1_1, cp_1_2 .. cp_2, .. ; checkpoint i owns the polyline from
 * its mark through its sub-marks to the next checkpoint's mark, the last one's closes on cp_1; then the distances
 * along the track. Valid with two checkpoints or more. (Returns 0 when a table was still loaded, as the original.) */
int raceLoadCheckpoints(MODOBJ *level)
{
    MODOBJ *folder, *mark, *first = NULL, *prev = NULL, *sub;
    RACECP *cur = NULL;
    char name[0x20], subName[0x20];
    int had = s_cpCount != 0, i, e;
    s_cpValid = 0;
    s_cpCount = 0;
    s_trackLen = 0.0f;
    if (had)
        return 0;
    folder = level ? modFindName(level, "Checkpoints", MOD_FOLD, 0) : NULL;
    if (!folder) {
        logErr("folder 'Checkpoints' not found !");
        return 1;
    }
    raceReadMarkProps(folder, &s_defWidth, &s_defHeight, &s_defExpand, 2.0f, 1.0f, 0.1f);
    for (;;) {
        sprintf(name, "cp_%d", s_cpCount + 1);
        mark = modFindName(folder, name, MOD_MARK, 0);
        if (!mark)
            break;
        if (s_cpCount > RACECP_MAX - 1) {   /* (the original: > 7) */
            logErr("Too many checkpoints");
            return 0;
        }
        if (s_cpCount != 0) {           /* the previous checkpoint's last corridor ends here */
            if (!raceBuildCorridor(cur->edge[cur->nEdges], prev, mark))
                return 0;
            cur->nEdges++;
        } else {
            first = mark;
        }
        cur = &s_cp[s_cpCount];
        memcpy(cur->pos, markPos(mark), 12);
        cur->nEdges = 0;
        prev = mark;
        for (;;) {
            sprintf(subName, "%s_%d", name, cur->nEdges + 1);
            sub = modFindName(mark, subName, MOD_MARK, 0);
            if (!sub)
                break;
            if (cur->nEdges > 0x1f) {
                logErr("Too many edges in checkpoint");
                return 0;
            }
            if (!raceBuildCorridor(cur->edge[cur->nEdges], prev, sub))
                return 0;
            cur->nEdges++;
            prev = sub;
        }
        s_cpCount++;
    }
    if (s_cpCount != 0) {               /* the last checkpoint's chain closes on cp_1 */
        if (!raceBuildCorridor(cur->edge[cur->nEdges], prev, first))
            return 0;
        cur->nEdges++;
    }
    if (s_cpCount < 2) {
        s_cpValid = 0;
        return 1;
    }
    s_trackLen = 0.0f;
    for (i = 0; i < s_cpCount; i++) {
        s_cp[i].startDist = s_trackLen;
        for (e = 0; e < s_cp[i].nEdges; e++) {
            s_cp[i].edge[e][14] = s_trackLen;
            s_trackLen = s_trackLen + s_cp[i].edge[e][12];
        }
    }
    s_cpValid = 1;
    logLevel(5, "RACE: %i checkpoints, track length %.2f (corridor width %.2f, height %.2f, expand %.2f)\n",
             s_cpCount, s_trackLen, s_defWidth, s_defHeight, s_defExpand);
    for (i = 0; i < s_cpCount; i++)
        logLevel(5, "RACE: cp_%i at %.2f %.2f %.2f, %i corridor(s), from %.2f\n", i + 1, s_cp[i].pos[0],
                 s_cp[i].pos[1], s_cp[i].pos[2], s_cp[i].nEdges, s_cp[i].startDist);
    return 1;
}

/* @ 0x4e99c0 */
int raceCpValid(void)
{
    return s_cpValid;
}

/* @ 0x4e99e0 */
int raceCpCount(void)
{
    return s_cpValid ? s_cpCount : 0;
}

/* @ 0x4e99d0 */
float raceTrackLength(void)
{
    return s_trackLen;
}

/* @ 0x4e9a00 */
int raceCpGet(int i, float *pos, float *startDist)
{
    if (!s_cpValid || i < 0 || i >= s_cpCount)
        return 0;
    if (pos)
        memcpy(pos, s_cp[i].pos, 12);
    if (startDist)
        *startDist = s_cp[i].startDist;
    return 1;
}

/* @ 0x4e9a70 */
int raceCpEdgeCount(int i)
{
    return s_cpValid && i >= 0 && i < s_cpCount ? s_cp[i].nEdges : 0;
}

/* @ 0x4e9aa0 */
const float *raceCpEdge(int i, int e)
{
    if (!s_cpValid || i < 0 || i >= s_cpCount || e < 0 || e >= s_cp[i].nEdges)
        return NULL;
    return s_cp[i].edge[e];
}

/* ---- the checkpoint sounds ('A_CP') ---- */

static SNDCHAN *s_chanCp;           /* 0x165c538 the `Checkpoint` channel: cp, cp_beside, cp_start, cp_reset,
                                     * cp_wrongway */
static SNDCHAN *s_chanPrestart;     /* 0x165c540 the `Prestart` channel: prestart */

/* @ 0x52ac60  (A_CP 0x6d) the two channels of the database's SNCH objects (0x165c534 / 0x165c53c) */
void raceCpSoundsCreate(void)
{
    MODOBJ *db = modGetDBRoot(), *o;
    raceCpSoundsFree();
    o = db ? modFindName(db, "Checkpoint", MOD_SNCH, 0) : NULL;
    if (o) {
        s_chanCp = sndChannelCreate(o);
        if (s_chanCp && sndChannelCount(s_chanCp) != 5)
            logErr("incorrect number of sounds in CP channel");
    }
    o = db ? modFindName(db, "Prestart", MOD_SNCH, 0) : NULL;
    if (o)
        s_chanPrestart = sndChannelCreate(o);
    logLevel(5, "RACE: sound channels Checkpoint %s, Prestart %s\n", s_chanCp ? "ok" : "missing",
             s_chanPrestart ? "ok" : "missing");
}

/* @ 0x52acb0  (A_CP 0x6e) */
void raceCpSoundsFree(void)
{
    if (s_chanCp)
        sndChannelDestroy(s_chanCp);
    if (s_chanPrestart)
        sndChannelDestroy(s_chanPrestart);
    s_chanCp = NULL;
    s_chanPrestart = NULL;
}

/* @ 0x52a870 (the sound messages)  0x25d cp, 0x25e cp_beside, 0x25f cp_reset, 0x27c cp_wrongway */
void raceCpSound(int msg)
{
    int snd = msg == 0x25d ? 0 : msg == 0x25e ? 1 : msg == 0x25f ? 3 : msg == 0x27c ? 4 : -1;
    if (snd >= 0 && s_chanCp)
        sndChannelPlay(s_chanCp, snd);
    if (msg != 0x27c)                   /* rebuild only: what was asked for and what the channel plays now */
        logLevel(5, "RACE: A_CP sound message 0x%x -> sound %i of `Checkpoint`: channel %s, now playing %i\n", msg,
                 snd, s_chanCp ? "ok" : "missing", s_chanCp ? sndChannelCurrent(s_chanCp) : -1);
}

/* @ 0x52a810  the start: cp_start; in the modes 1 / 4 / 5 / 6 also prestart */
void raceStartSound(void)
{
    int mode = gsGetMode();
    if (s_chanCp)
        sndChannelPlay(s_chanCp, 2);
    if (mode != 1 && mode != 5 && mode != 6 && mode != 4)
        return;
    if (s_chanPrestart)
        sndChannelPlay(s_chanPrestart, 0);
}

/* ---- the race clock ---- */

static float s_clock;               /* 0x1499c18 */
static float s_startTime = -1.0f;   /* 0x14b106c (-1: not started) */

/* @ 0x4a0e90  (mode 8: the network clock 0x1499a5c, src\net\gmnet.c) */
float raceClock(void)
{
    if (gsGetMode() == 8)
        return netClockGet();
    return s_clock;
}

/* @ 0x4a0e20 */
void raceClockReset(void)
{
    if (gsGetMode() == 8) {
        netClockReset();
        return;
    }
    s_clock = 0.0f;
}

/* @ 0x4a0ec0 -> 0x4ebfa0  the clock runs unless the gmp is idle (mode 8: the network clock follows the host's;
 * mode 7: the host's clock into the GSRV bundle) */
void raceClockAdvance(float dt)
{
    if (gmpIsGMPIdle())
        return;
    if (gsGetMode() != 8)
        s_clock = s_clock + dt;
    netClockFrame(dt, s_clock);
}

/* @ 0x4e9fc0  (RACE 0x259) */
void raceSetStartTime(void)
{
    s_startTime = raceClock();
    luaEvRaceStart();                           /* (modern Lua: the scripts' onRaceStart at GO) */
}

/* ---- the racer records ---- */

static RACERREC s_rec[6];            /* 0x14b1070 */
static int s_nRec;                  /* 0x14b12c8 */
static int s_finished;              /* 0x14b1068 the finish order's counter */
static int s_placeLogged[6];        /* rebuild only: each racer's place when last logged */
static int s_raceGen;               /* rebuild only (Discord): counted up by every raceRacersInit */
static float s_lagTime;             /* 0x14b12d0 mode 10: the seconds the lag was at least TwoPlayers/lagMetre */

/* @ 0x4e9e50  a record for every '$CAR' (at most 6): lap 0, next checkpoint 0, no best lap, the progress snaps;
 * the finish counter and the start time cleared */
int raceRacersInit(void)
{
    int i, n;
    s_nRec = 0;
    if (!raceCpValid())
        return 1;
    n = racersCarCount();
    for (i = 0; i < n; i++) {
        RACECAR *car = racersCar(i);
        if (s_nRec > 5) {
            logErr("Too many cars -> can't initialize race");
            s_nRec = 0;
            return 0;
        }
        memset(&s_rec[s_nRec], 0, sizeof(RACERREC));
        s_rec[s_nRec].car = car;
        if (car)
            s_nRec++;
    }
    for (i = 0; i < s_nRec; i++) {
        s_rec[i].lap = 0;
        s_rec[i].nextCp = 0;
        s_rec[i].bestLap = 2e6f;
        s_rec[i].minDist = 2e6f;
        s_rec[i].finalPlace = -1;
        s_rec[i].snap = 1;
        s_placeLogged[i] = -1;
    }
    s_finished = 0;
    s_startTime = -1.0f;
    s_lagTime = 0.0f;
    s_raceGen++;                       /* (rebuild only: the Discord presence's new race) */
    /* (the race clock 0x4a0e20 is not reset here: the original does it in GSYS 0x4a3c90, the race reset of "Race
     * again" (raceScriptRaceAgain), and at the map's start (race.c GMP_INIT). A ghost race's Reset (0x4f6b50)
     * calls this function too; with the clock reset here the road cars, which replay their paths by the clock,
     * stood still after it until the clock came back to their start times) */
    logLevel(5, "RACE: %i racer record(s), %i lap(s)\n", s_nRec, gsGetLaps());
    return 1;
}

/* @ 0x4eaf50 */
/* the records (src\game\netcar.c: the network's race table 0x4ea630 works on them) */
RACERREC *raceRecords(int *n)
{
    *n = s_nRec;
    return s_rec;
}

RACERREC *raceFindRacer(const RACECAR *car)
{
    int i;
    if (!raceCpValid())
        return NULL;
    for (i = 0; i < s_nRec; i++)
        if (s_rec[i].car == car)
            return &s_rec[i];
    return NULL;
}

/* @ 0x4ea290 */
int raceGetRacer(const RACECAR *car, int *place, float *total, float *lapTime, float *bestLap, int *lap)
{
    const RACERREC *r = raceFindRacer(car);
    if (!r)
        return 0;
    if (place)
        *place = r->place;
    if (total)
        *total = r->lap == 0 ? 0.0f : (float)raceAbsDistance(s_trackLen, r->lap, r->lapDist);
    if (lapTime)
        *lapTime = r->lapTime;
    if (bestLap)
        *bestLap = r->bestLap;
    if (lap)
        *lap = r->lap;
    return 1;
}

/* rebuild only (the Discord presence, src\modern\discord.c; not in the original): player 0's record - lap (+0x08),
 * place (+0x24), finish place (+0x28) and controller state (+0x04) -, the number of records (0x14b12c8), the race's
 * generation (counted by raceRacersInit: the map's start and every "Race again") and the seconds since GO on the
 * race clock (-1 before GO). 0 without player 0's record. */
int racePlayerStatus(int *lap, int *place, int *finalPlace, int *state, int *count, int *gen, float *elapsed)
{
    const RACERREC *r = raceFindRacer(racersPlayerCar(0));
    if (count)
        *count = s_nRec;
    if (gen)
        *gen = s_raceGen;
    if (elapsed)
        *elapsed = s_startTime > -1e-06f ? raceClock() - s_startTime : -1.0f;
    if (!r)
        return 0;
    if (lap)
        *lap = r->lap;
    if (place)
        *place = r->place;
    if (finalPlace)
        *finalPlace = r->finalPlace;
    if (state)
        *state = r->state;
    return 1;
}

/* @ 0x4e9fd0  after a car reset the progress jumps instead of gliding */
void raceSnapProgress(const RACECAR *car)
{
    RACERREC *r = raceFindRacer(car);
    if (r)
        r->snap = 1;
}

static int raceProgress(RACERREC *r, float dt);

/* @ 0x4e9ff0  a car's record takes a lap (the ghost car with the player's lap, 0x4fc020): the lap (+ 8), the snap
 * flag (+ 0x34), the next checkpoint 1 (+ 0x4c), the progress at once (0x4eb7e0 with 0.0001) */
void raceSetLap(const RACECAR *car, int lap)
{
    RACERREC *r = raceFindRacer(car);
    if (!r)
        return;
    r->lap = lap;
    r->snap = 1;
    {
        int n = raceCpCount();
        r->nextCp = modeReverseCheckpoints() && n > 0 ? (lap > 0 ? n - 1 : 0) : 1;
    }
    raceProgress(r, 0.0001f);
}

/* @ 0x4ea030  the last checkpoint passed, -1 without a record */
int raceLastCheckpoint(const RACECAR *car)
{
    const RACERREC *r = raceFindRacer(car);
    int n = raceCpCount();
    if (!r || n < 1)
        return -1;
    if (modeReverseCheckpoints() && !(r->lap == 0 && r->nextCp == 0))
        return (r->nextCp + 1) % n;
    return (r->nextCp - 1 + n) % n;
}

/* @ 0x4a5310 */
int racePlayerFinished(int player)
{
    const RACECAR *car = racersPlayerCar(player);
    return car && car->state == 2;
}

static int isPlayerCar(const RACECAR *car)
{
    return car == racersPlayerCar(0) || car == racersPlayerCar(1);
}

/* @ 0x4eac40  the racer has finished: state 2 in the record and the controller, the finish order; the "Finish"
 * picture for a player's car; the chat line 0x4e8a "%s finished the race" (chat.c). */
static void raceFinishRacer(RACERREC *r)
{
    r->state = 2;
    r->car->state = 2;
    r->finalPlace = s_finished;
    s_finished++;
    logLevel(5, "RACE: racer %i (%s) finished the race: order %i, time %.2f\n", r->car->index, r->car->name,
             r->finalPlace + 1, r->raceTime);
    if (chatGate(r->car->type, 1, 1))           /* 0x4eac78: the chat line 0x4e8a "%s finished the race" */
        chatLine(1, 0x4e8a, r->car->name);
    if (!isPlayerCar(r->car))
        return;
    cockpitMessage(r->car != racersPlayerCar(0), 8, 2.0f, 0.0f, 1);
}

/* @ 0x4eb420  the lap just closed (not the run-up to the line): the best lap ("best lap" picture from the third
 * crossing on, not in the modes 2 / 3), the profile's best lap for the player's car (0x4c5660, raceresults.c) and
 * the lap time's band */
static void raceBestLap(RACERREC *r)
{
    int type = r->car->type;
    if (type == 4 || r->lap <= 1)
        return;
    if (type != 3 && r->lapTime < r->bestLap) {
        r->bestLap = r->lapTime;
        if (gsGetMode() != 2 && gsGetMode() != 3 && r->lap > 2)
            cockpitMessage(r->car != racersPlayerCar(0), 10, 2.0f, 0.0f, 1);
    }
    if (type == 0)                              /* 0x4eb49b */
        resultsLapRecord();
    cockpitLapBanner(r->car != racersPlayerCar(0), r->lapTime);
}

/* @ 0x4eab90  the start / finish line (checkpoint 0) passed: the lap counts, the finish after the last lap (not
 * in the ghost / network races 0x149a710 & 0xc0, not in mode 10), the broadcast 0x25a with the car.
 * A racing car that closed a lap gets the chat line 0x4e8c "%s finished %s lap" (chat.c). */
static void raceLapCrossed(RACERREC *r)
{
    r->lap++;
    if (!(g_gameFlags & 0xc0)) {
        if (gsGetMode() != 10 && gsGetLaps() < r->lap)
            raceFinishRacer(r);
    } else {
        r->snap = 1;
    }
    if (r->state != 2 && r->lap > 1) {
        logLevel(5, "RACE: racer %i (%s) finished lap %i in %.2f (race time %.2f)\n", r->car->index, r->car->name,
                 r->lap - 1, r->lapTime, r->raceTime);
        /* 0x4eabd7: the chat line 0x4e8c "%s finished %s lap" with the language string lap + 2 (0x401800) */
        if (chatGate(r->car->type, 1, 1))
            chatLine(1, 0x4e8c, r->car->name, crsConvertPtr((unsigned)(r->lap + 2) & 0xffff));
    } else if (r->lap == 1)
        logLevel(5, "RACE: racer %i (%s) crossed the start line: lap 1 (race time %.2f)\n", r->car->index,
                 r->car->name, r->raceTime);
    if (r->lap > 1)                             /* (modern Lua: the scripts' onLap, the lap just closed) */
        luaEvLap(r->car->index, r->lap - 1, r->lapTime);
    raceBestLap(r);
    gmpBroadcastMsg(0x25a, r->car, 0);
    r->lapTime = 0.0f;
}

/* @ 0x4eaa40  the checkpoint pass: the car's origin within 1.6 (a car on its path, type 1: 2.88) of the next
 * checkpoint's mark; checkpoint 0 is the line; a player's car hears `cp` and its "beside" watch restarts; every
 * car's booster gets 10 (0x4f3900); the view's arrow retargets (0x4e9040). */
static void raceArrowRetarget(int view);
static int racePassCheckpoint(RACERREC *r)
{
    float p[3], c[3], d;
    int passed = r->nextCp;
    if (devNoclipSkipCheckpoint(r->car))        /* (modern developer mode: no pass counts while flying noclip) */
        return 0;
    memcpy(p, r->car->matrix + 12, 12);         /* 0x40cbb0 */
    if (!raceCpGet(r->nextCp, c, NULL))
        return 0;
    d = racePointDist(p, c);
    if (r->car->type == 1) {
        if (d > 2.8799999f)
            return 0;
    } else if (d > 1.6f) {
        return 0;
    }
    if (r->nextCp == 0)
        raceLapCrossed(r);
    if (modeReverseCheckpoints())
        r->nextCp = (r->nextCp + raceCpCount() - 1) % raceCpCount();
    else
        r->nextCp = (r->nextCp + 1) % raceCpCount();
    if (isPlayerCar(r->car)) {
        raceCpSound(0x25d);
        r->minDist = 2e6f;
        r->besideDone = 0;
        raceArrowRetarget(r->car != racersPlayerCar(0));
        logLevel(5, "RACE: player passed cp_%i (%.2f away), lap %i, lap time %.2f, next cp_%i\n", passed + 1, d,
                 r->lap, r->lapTime, r->nextCp + 1);
    }
    if (r->car)
        racersBoostAdd(r->car, 10.0f);
    luaEvCheckpoint(r->car->index, passed + 1);    /* (modern Lua: the scripts' onCheckpoint, cp_<n>) */
    return 1;
}

/* @ 0x4ebba0  the corridor holding the car: first those of the segment before the next checkpoint, from its last
 * one backwards (state 1), then every other segment's (state 2), else none (state 0) */
/* Before the first start/finish crossing the target is still cp_1, but Reverse approaches it along the
 * opposite side of the line (the cp_1 -> cp_2 physical segment, traversed backwards). After the crossing,
 * the target order is cp_N, cp_(N-1), ... cp_2, cp_1. */
static int raceReverseRunUp(const RACERREC *r)
{
    return modeReverseCheckpoints() && r && r->lap == 0 && r->nextCp == 0;
}

/* Convert a forward physical corridor into the reverse route's distance coordinate. */
static void raceReverseCorridorDistance(const float *edge, float frac, float target, float *dist, float *toCp)
{
    float cum = s_trackLen - (edge[14] + edge[12]);
    corridorDistance(cum, edge[12], 1.0f - frac, target, dist, toCp);
}

static float raceReverseCheckpointDistance(int cp, int target)
{
    if (cp == 0)
        return target ? s_trackLen : 0.0f;
    return s_trackLen - s_cp[cp].startDist;
}

/* @ 0x4ebba0  the corridor holding the car: first those of the segment before the next checkpoint, from its last
 * one backwards (state 1), then every other segment's (state 2), else none (state 0). Reverse uses the segment
 * beginning at the target checkpoint: the car traverses its physical edges from end to start. */
static int raceFindCorridor(RACERREC *r)
{
    const float *p = r->car->matrix + 12, *edge;
    int n = raceCpCount(), reverse = modeReverseCheckpoints();
    int s = reverse ? r->nextCp : (n - 1 + r->nextCp) % n, e, c;
    float f;
    for (e = raceCpEdgeCount(s) - 1; e >= 0; e--)
        if ((edge = raceCpEdge(s, e)) != NULL && corridorContains(p, edge, &f)) {
            r->corrEdge = e;
            r->corrCp = s;
            r->corrState = 1;
            r->frac = f;
            return 1;
        }
    for (c = 0; c < n; c++) {
        if (c == s)
            continue;
        for (e = 0; e < raceCpEdgeCount(c); e++)
            if ((edge = raceCpEdge(c, e)) != NULL && corridorContains(p, edge, &f)) {
                r->corrEdge = e;
                r->corrCp = c;
                r->corrState = 2;
                r->frac = f;
                return 1;
            }
    }
    r->corrState = 0;
    return 1;
}

/* @ 0x4eb7e0  the progress along the track: the corridor's distance (a car outside every corridor stays on its
 * last one, projected; one that never was in one gets an estimate from the straight distance), the total moved
 * towards it at 35 m/s (0x49d8d0) unless the snap flag is set */
static int raceProgress(RACERREC *r, float dt)
{
    int prevState = r->corrState, prevCp = r->corrCp, prevEdge = r->corrEdge;
    int reverse = modeReverseCheckpoints();
    float cpPos[3], distAtCp, dist = 0.0f, toCp = 0.0f, target;
    const float *edge = NULL;
    if (!raceCpGet(r->nextCp, cpPos, &distAtCp))
        return 0;
    if (reverse)
        distAtCp = raceReverseCheckpointDistance(r->nextCp, 1);
    else if (r->nextCp == 0)
        distAtCp = s_trackLen;
    raceFindCorridor(r);
    if (r->corrState != 0) {
        edge = raceCpEdge(r->corrCp, r->corrEdge);
        if (!edge)
            return 0;
    }
    if (r->corrState == 1) {
        if (reverse)
            raceReverseCorridorDistance(edge, r->frac, distAtCp, &dist, &toCp);
        else
            corridorDistance(edge[14], edge[12], r->frac, distAtCp, &dist, &toCp);
    } else if (r->corrState == 2) {
        if (reverse) {
            float revCum = s_trackLen - (edge[14] + edge[12]);
            r->cpAhead = corridorDistanceWrapped(revCum, edge[12], 1.0f - r->frac, distAtCp,
                                                  s_trackLen, &dist, &toCp);
        } else
            r->cpAhead = corridorDistanceWrapped(edge[14], edge[12], r->frac, distAtCp, s_trackLen, &dist, &toCp);
    } else {
        if (prevState != 0 && (edge = raceCpEdge(prevCp, prevEdge)) != NULL) {
            const float *p = r->car->matrix + 12;
            float rx = p[0] - edge[0], ry = p[1] - edge[1], rz = p[2] - edge[2], len = edge[12];
            float f = rx * edge[3] + ry * edge[4] + rz * edge[5];
            r->corrState = prevState;
            r->corrCp = prevCp;
            r->corrEdge = prevEdge;
            if (!(f >= 0.0f))
                f = 0.0f;
            else if (!(f <= len))
                f = 1.0f;
            else if (fabsf(len) >= 1e-06f)
                f = f / len;
            else
                f = 0.0f;
            r->frac = f;
            if (prevState == 1) {
                if (reverse)
                    raceReverseCorridorDistance(edge, f, distAtCp, &dist, &toCp);
                else
                    corridorDistance(edge[14], edge[12], f, distAtCp, &dist, &toCp);
            } else if (prevState == 2) {
                if (reverse) {
                    float revCum = s_trackLen - (edge[14] + edge[12]);
                    r->cpAhead = corridorDistanceWrapped(revCum, edge[12], 1.0f - f, distAtCp,
                                                          s_trackLen, &dist, &toCp);
                } else
                    r->cpAhead = corridorDistanceWrapped(edge[14], edge[12], f, distAtCp, s_trackLen, &dist, &toCp);
            }
        }
        if (r->corrState == 0) {
            dist = (distAtCp - racePointDist(r->car->matrix + 12, cpPos)) * 0.75f;
            toCp = (distAtCp - dist) * 1.7f;
        }
    }
    target = (float)raceAbsDistance(s_trackLen, r->lap, dist);
    if (r->snap == 0) {
        r->smooth = (float)moveTowards(r->smooth, target, 35.0f, dt);
    } else {
        r->snap = 0;
        r->smooth = target;
    }
    r->lapDist = (float)raceLapDistance(s_trackLen, r->lap, r->smooth);
    r->toCp = toCp;
    return 1;
}

/* a racer's car is hidden (object + 4 bit 2): a ghost without a recording (racers.c, 0x4f2910 / 0x4f1f40) */
static int carHidden(const RACECAR *c)
{
    return c && c->flags && (*c->flags & 2);
}

/* @ 0x4ea920  every racer's total distance, then relative to player 0's with the time gap: the distance over the
 * average speed of the car that is behind (at least 3 m/s). A hidden car (object flags & 2) gets -2e6 - 5 i as both
 * (it sorts behind everyone and its gap is never shown). The table's first loop skips the cars without car data
 * (obj + 0xe8): every rebuilt racer has it. */
static void raceGaps(int n, RACERREC *tab)
{
    const RACECAR *player = racersPlayerCar(0);
    float pTotal = 0.0f, pSpeed = 0.0f;
    int i;
    for (i = 0; i < n; i++) {
        if (!tab[i].car)
            continue;
        tab[i].total = (float)raceAbsDistance(s_trackLen, tab[i].lap, tab[i].lapDist);
        if (tab[i].car == player) {
            pTotal = tab[i].total;
            pSpeed = tab[i].avgSpeed;
        }
    }
    for (i = 0; i < n; i++) {
        if (tab[i].car == player) {
            tab[i].gap = 0.0f;
            tab[i].total = 0.0f;
        } else if (carHidden(tab[i].car)) {
            float d = -2e6f - (float)i * 5.0f;
            tab[i].total = d;
            tab[i].gap = d;
        } else {
            float d = tab[i].total - pTotal, v = pSpeed;
            tab[i].total = d;
            if (d <= 0.0f)
                v = tab[i].avgSpeed;
            if (v < 3.0f)
                v = 3.0f;
            tab[i].gap = d / v;
        }
    }
}

/* @ 0x4eaee0 */
static int racerCompare(const void *a, const void *b)
{
    return racerCompareMode((const RACERREC *)a, (const RACERREC *)b, gsGetMode());
}

/* @ 0x4eb6c0  the straight distance to the next checkpoint and its minimum since the last pass; a car that came
 * within 4 of it and is now more than 5 away has missed it: `cp_beside`, once */
static void raceCheckpointBeside(RACERREC *r)
{
    float c[3], d, m;
    if (!raceCpGet(r->nextCp, c, NULL))
        return;
    d = racePointDist(c, r->car->matrix + 12);
    r->distToCp = d;
    m = d;
    if (r->minDist < d)
        m = r->minDist;
    r->minDist = m;
    if (r->besideDone == 0 && d > 5.0f && m < 4.0f) {
        raceCpSound(0x25e);
        r->besideDone = 1;
        logLevel(5, "RACE: player missed cp_%i (came within %.2f, now %.2f away): cp_beside\n", r->nextCp + 1, m,
                 d);
    }
}

/* ---- the direction arrow and the wrong way (0x4e8fc0 / 0x4e9040 / 0x4e9070) ---- */

typedef struct RACEARROW {          /* 0x14acb08, 0x2c bytes per view */
    float turnRate;                 /* +0x00 degrees a second (90) */
    float fadeRate;                 /* +0x04 (1) */
    int retarget;                   /* +0x08 a checkpoint was passed: the arrow turns fast to its new target */
    int fast;                       /* +0x0c */
    float blink;                    /* +0x10 */
    float angle;                    /* +0x14 */
    float targetAngle;              /* +0x18 the camera's direction against the track's, degrees */
    float one;                      /* +0x1c 1.0 */
    float value;                    /* +0x20 */
    float targetValue;              /* +0x24 the share of the way to the next checkpoint still ahead */
    float wrong;                    /* +0x28 the wrong-way timer: up by dt facing back (to 12), down by 3 dt */
} RACEARROW;

static RACEARROW s_arrow[2];
static int s_wrongLogged[2];        /* rebuild only: the flag when last logged */

/* @ 0x4e8fc0 */
int raceArrowReset(int view)
{
    RACEARROW *a = &s_arrow[view];
    memset(a, 0, sizeof(*a));
    a->turnRate = 90.0f;
    a->fadeRate = 1.0f;
    a->one = 1.0f;
    a->value = 1.0f;
    a->targetValue = 1.0f;
    cockpitSetWrongWay(view, 0);
    return 1;
}

/* @ 0x4e9040 */
static void raceArrowRetarget(int view)
{
    s_arrow[view].retarget = 1;
    s_arrow[view].blink = -1.0f;
}

/* @ 0x4e9070  (a view's racing car) the track's direction where the car is: the corridor's (the next one's in
 * its last tenth; backwards when the next checkpoint lies behind), else towards the next checkpoint; against the
 * view camera's direction it drives the wrong-way timer: over 6 s the wrong-way flag is up, unless the car is
 * within 8 (x / z) of the checkpoint it passed last; then the arrow's angle and value (read by the 3D arrow
 * 0x4b10b0 through 0x4e9650). */
static int raceArrowAndWrongWay(int view, RACERREC *r, float dt)
{
    static const float zAxis[3] = {0.0f, 0.0f, 1.0f};      /* 0x55e9b0 */
    RACEARROW *a;
    R3D_CAMERA *cam;
    const float *edge = NULL;
    float track[3], dir[3], p[3], c[3], q[3], from, to, toCp, seg, rate;
    int wrong = 0, e, cp;
    if (!r)
        return raceArrowReset(view);
    cam = viewGet(view);                /* 0x487300 */
    if (!cam)
        return 0;
    a = &s_arrow[view];
    if (!a->fast) {
        int neg = 0, reverse = modeReverseCheckpoints(), n = raceCpCount();
        if (r->corrState == 1) {
            e = r->corrEdge;
            if (reverse) {
                neg = 1;
                if (r->frac < 0.1f) {
                    if (e > 0)
                        edge = raceCpEdge(r->corrCp, e - 1);
                    else {
                        cp = (r->corrCp + n - 1) % n;
                        edge = raceCpEdge(cp, raceCpEdgeCount(cp) - 1);
                    }
                } else
                    edge = raceCpEdge(r->corrCp, e);
            } else {
                if (r->frac > 0.9f)
                    e++;
                edge = raceCpEdge(r->corrCp, e);
            }
        } else if (r->corrState == 2) {
            if (reverse) {
                e = r->corrEdge;
                neg = 1;
                if (r->frac < 0.1f) {
                    if (e > 0)
                        edge = raceCpEdge(r->corrCp, e - 1);
                    else {
                        cp = (r->corrCp + n - 1) % n;
                        edge = raceCpEdge(cp, raceCpEdgeCount(cp) - 1);
                    }
                } else
                    edge = raceCpEdge(r->corrCp, e);
            } else if (!r->cpAhead) {
                e = r->corrEdge;
                neg = 1;
                if (r->frac >= 0.1f)
                    edge = raceCpEdge(r->corrCp, e);
                else if (e != 0)
                    edge = raceCpEdge(r->corrCp, e - 1);
                else if (r->corrCp != r->nextCp) {
                    cp = (raceCpCount() - 1 + r->corrCp) % raceCpCount();
                    edge = raceCpEdge(cp, raceCpEdgeCount(cp) - 1);
                }
            } else {
                e = r->corrEdge;
                cp = r->corrCp;
                if (!(r->frac <= 0.9f)) {
                    e++;
                    if (e == raceCpEdgeCount(r->corrCp)) {
                        e = 0;
                        cp = (r->corrCp + 1) % raceCpCount();
                    }
                }
                edge = raceCpEdge(cp, e);
            }
        }
        if (edge) {
            track[0] = neg ? -edge[3] : edge[3];
            track[1] = neg ? -edge[4] : edge[4];
            track[2] = neg ? -edge[5] : edge[5];
        } else {
            memcpy(p, r->car->matrix + 12, 12);
            if (!raceCpGet(r->nextCp, c, NULL))
                memcpy(track, zAxis, 12);
            else {
                track[0] = c[0] - p[0];
                track[1] = c[1] - p[1];
                track[2] = c[2] - p[2];
            }
        }
        camGetDir(cam, dir);            /* 0x4067a0's fourth vector */
        if (0.0f <= dir[0] * track[0] + dir[1] * track[1] + dir[2] * track[2]) {
            if (0.0f < a->wrong)
                a->wrong = a->wrong - dt * 3.0f;
        } else if (a->wrong < 12.0f) {
            a->wrong = dt + a->wrong;
        }
        if (a->wrong > 6.0f) {
            cp = reverse ? (raceReverseRunUp(r) ? r->nextCp : (r->nextCp + 1) % n)
                         : (r->nextCp + n - 1) % n;
            wrong = 1;
            if (raceCpGet(cp, q, NULL)) {
                memcpy(p, r->car->matrix + 12, 12);
                if (sqrtf((q[0] - p[0]) * (q[0] - p[0]) + (q[2] - p[2]) * (q[2] - p[2])) < 8.0f)
                    wrong = 0;
            }
        }
        if (hudPartHidden(HUDP_WRONGWAY))   /* (modern Lua rc.hudParts{wrongWay = false}: no sign, no sound) */
            wrong = 0;
        cockpitSetWrongWay(view, wrong);
        if (wrong != s_wrongLogged[view]) {     /* rebuild only: the log */
            s_wrongLogged[view] = wrong;
            logLevel(5, "RACE: view %i wrong way %s (timer %.2f s, next cp_%i) (0x4e9070)\n", view,
                     wrong ? "on" : "off", a->wrong, r->nextCp + 1);
        }
        a->blink = a->blink - dt;
        if (a->blink < 0.0f) {
            a->blink = -1.0f;
            if (r->minDist < 5.0f || wrong)
                a->blink = 0.5f;
        }
        a->targetAngle = (float)vecYawAngle(dir, track);
        if (wrong) {
            a->targetValue = 0.0f;
            goto turn;
        }
    }
    if (modeReverseCheckpoints()) {
        int prev = (r->nextCp + 1) % raceCpCount();
        from = prev == 0 ? 0.0f : s_trackLen - s_cp[prev].startDist;
        to = r->nextCp == 0 ? s_trackLen : s_trackLen - s_cp[r->nextCp].startDist;
    } else if (r->nextCp == 0) {
        from = 0.0f;
        raceCpGet(raceCpCount() - 1, NULL, &from);
        to = raceTrackLength();
    } else {
        from = to = 0.0f;
        raceCpGet(r->nextCp - 1, NULL, &from);
        raceCpGet(r->nextCp, NULL, &to);
    }
    toCp = r->toCp;
    seg = to - from;
    if (!(0.0f <= toCp))
        a->targetValue = 0.0f;
    else if (!(toCp <= seg))
        a->targetValue = 1.0f;
    else if (fabsf(seg) >= 1e-06f)
        a->targetValue = toCp / seg;
    else
        a->targetValue = 0.0f;
turn:
    a->one = 1.0f;
    if (a->retarget) {
        a->fast = 1;
        a->retarget = 0;
    }
    if (!a->fast) {
        a->angle = (float)angleApproach(a->angle, a->targetAngle, dt * a->turnRate);
        rate = a->fadeRate;
    } else {
        a->angle = (float)angleApproach(a->angle, a->targetAngle, dt * a->turnRate * 10.0f);
        angleWrap180InPlace(&a->angle);
        angleWrap180InPlace(&a->targetAngle);
        if (fabsf(a->angle - a->targetAngle) < 1.0f)
            a->fast = 0;
        rate = a->fadeRate * 10.0f;
    }
    if (a->targetValue - 1e-06f <= a->value) {
        if (a->targetValue + 1e-06f < a->value) {
            a->value = a->value - rate * dt;
            if (a->value < a->targetValue)
                a->value = a->targetValue;
        }
    } else {
        a->value = rate * dt + a->value;
        if (a->targetValue < a->value)
            a->value = a->targetValue;
    }
    return 1;
}

/* @ 0x4e9650  what the 3D arrow (0x4b10b0) reads of a view's record: the angle, 0, the value (the share of the way
 * to the next checkpoint), the 1.0 and whether it shows now (hidden while the blink timer is above 0.25) */
int raceArrowGet(int view, float *angle, float *zero, float *value, float *scale, int *show)
{
    const RACEARROW *a = &s_arrow[view];
    *angle = a->angle;
    *zero = 0.0f;
    *value = a->value;
    *scale = a->one;
    *show = 1;
    if (a->blink > 0.25f)
        *show = 0;
    return 1;
}

/* @ 0x4eb4d0  (a view's racer; single view modes) the overtaking signs: the nearest other car within 5 (and not
 * more than 1 above or below): the signed angle (x / z) from the car's direction to it gives the side (1 for a
 * positive angle, else 2) and the strength: 1 below 25 degrees, 0 above 155, linear between -> 0x4b2100. Hidden
 * cars (object flags & 2) are left out. */
static void raceOvertaking(RACERREC *r, int n, RACERREC *tab)
{
    float p[3], fwd[3], d[3], best[3] = {0.0f, 0.0f, 0.0f}, dist = 5.0f, a, s;
    double ang;
    int i;
    if (!r->car) {
        dialsOvertaking(0, 0.0f);
        return;
    }
    mtxGetPos(r->car->matrix, p);
    mtxGetAxisZ(r->car->matrix, fwd);
    for (i = 0; i < n; i++) {
        RACERREC *o = &tab[i];
        float l;
        if (o == r || !o->car || carHidden(o->car))
            continue;
        mtxGetPos(o->car->matrix, d);
        d[0] = d[0] - p[0];
        d[1] = d[1] - p[1];
        d[2] = d[2] - p[2];
        if (!(fabsf(d[1]) <= 1.0f))
            continue;
        l = sqrtf(d[1] * d[1] + d[0] * d[0] + d[2] * d[2]);
        if (l <= dist) {
            dist = l;
            best[0] = d[0], best[1] = d[1], best[2] = d[2];
        }
    }
    if (!(dist < 4.999999f)) {
        dialsOvertaking(0, 0.0f);
        return;
    }
    ang = vecYawAngle(fwd, best);       /* 0x410150 */
    a = (float)fabs(ang);
    if (a < 25.0f)
        s = 1.0f;
    else if (a > 155.0f)
        s = 0.0f;
    else
        s = 1.0f - (a - 25.0f) * 0.0076923077f;
    dialsOvertaking(ang > 0.0 ? 1 : 2, s);
}

/* @ 0x4eb370  a view's HUD feed: the cockpit's place / lap / times, the gauges (0x4b2130 with the speed 0x50b570,
 * its mark 0x50b8b0, the booster's charge and its maximum 0x50b960), the overtaking signs (0x4eb4d0, not in the
 * split screen modes), cp_beside, and for a racing car the arrow / wrong way (else its reset). */
static void raceFeedHud(RACERREC *r, int view, float dt, int n, RACERREC *tab)
{
    float speed, mark, charge, chargeMax;
    int mode;
    if (!r)
        return;
    cockpitFeedView(r, view);
    racersGauges(r->car, &speed, &mark, &charge, &chargeMax);
    dialsFeed(view, speed, mark, charge, chargeMax);
    mode = gsGetMode();
    if (mode != 9 && mode != 10)
        raceOvertaking(r, n, tab);
    raceCheckpointBeside(r);
    if (r->state == 1 && !modeNoCheckpoints())     /* (modern game modes: no arrow, no wrong way) */
        raceArrowAndWrongWay(view, r, dt);
    else
        raceArrowAndWrongWay(view, NULL, 0.0f);
}

/* (rebuild only, a test aid, default off) RCCARSRE_RESULTS=<s>: the results page (the script's ShowTable) <s>
 * seconds after GO, the race not finished - to look at the page without driving three laps */
static void resultsAid(float t)
{
    static int done;
    const char *e = getenv("RCCARSRE_RESULTS");
    float at;
    if (!e || !*e || s_startTime <= -1e-06f)
        return;
    at = (float)atof(e);
    if (t < at)
        done = 0;
    else if (!done) {
        done = 1;
        logLevel(5, "RACE: test aid RCCARSRE_RESULTS: the results page at %.2f s\n", t);
        resultsShow();
    }
}

/* (rebuild only, a test aid, default off) RCCARSRE_CHAMPWIN=<s>: the finish script `ChampionshipWin` <s> seconds
 * after GO as if the championship's last race were won (the race not finished); raceresults.c then also sets the
 * champion flag when the results page closes, so the champion's screen follows */
static void champWinAid(float t)
{
    static int done;
    const char *e = getenv("RCCARSRE_CHAMPWIN");
    if (!e || !*e || s_startTime <= -1e-06f)
        return;
    if (t < (float)atof(e))
        done = 0;
    else if (!done) {
        done = 1;
        logLevel(5, "RACE: test aid RCCARSRE_CHAMPWIN: ChampionshipWin at %.2f s\n", t);
        glexStart("ChampionshipWin");
    }
}

/* @ 0x4ea0a0  (the split screen's bar, mode 9) the share 0 .. 1 of the race's distance (laps x the track's
 * length) the car has driven; 0: the car has no record */
int raceDoneShare(const RACECAR *car, float *share)
{
    const RACERREC *r = raceFindRacer(car);
    float d, all;
    if (!r)
        return 0;
    if (!share)
        return 1;
    *share = r->lap == 0 ? 0.0f : (float)raceAbsDistance(raceTrackLength(), r->lap, r->lapDist);
    d = *share;
    all = (float)((double)raceTrackLength() * (float)gsGetLaps());
    if (d < 0.0f)
        *share = 0.0f;
    else if (all < d)
        *share = 1.0f;
    else if (fabs((double)all) < 1e-06f)
        *share = 0.0f;
    else
        *share = d / all;
    return 1;
}

/* @ 0x4ea170  (the split screen's bar, mode 10) player 0's lead over player 1 as -1 .. 1 of TwoPlayers/lagMetre
 * (1: player 0 is the lag ahead); 0 without a race type or a record */
double raceLagShare(void)
{
    const RACERREC *a, *b;
    int lag = 0;
    float d, lo;
    if (!gs2GetRaceType(&lag))
        return 0.0;
    a = raceFindRacer(racersPlayerCar(0));
    b = raceFindRacer(racersPlayerCar(1));
    if (!a || !b)
        return 0.0;
    d = a->total - b->total;
    lo = -(float)(unsigned)lag;
    if (d < lo)
        return -1.0;
    if ((float)(unsigned)lag < d)
        return 1.0;
    if (fabs((double)(unsigned)lag - lo) < 1e-06f)
        return 0.0;
    return (((double)d - lo) + ((double)d - lo)) / ((double)(unsigned)lag - lo) - 1.0;
}

/* @ 0x4eacf0  mode 10 (distance lag): over the records in placing order while they race (state 1), the first one
 * that is not player 0's car whose distance relative to player 0 (+ 0x20, from 0x4ea920) is at least
 * TwoPlayers/lagMetre adds the frame's time; past 7.5 s every racer finishes (0x4eac40) with the broadcast 0x25a.
 * As the original, the time is not cleared when the lag shrinks again (only by the records' set-up). */
static void raceLagTest(float dt)
{
    int lag = 0, i;
    if (gsGetMode() != 10 || !gs2GetRaceType(&lag))
        return;
    for (i = 0; i < s_nRec && s_rec[i].state == 1; i++) {
        if (s_rec[i].car == racersPlayerCar(0))
            continue;
        msgOverlayPrint(g_msgAddr, 0, 5, 0xffffffffu, "DIST LAG:=%.2f(%.2i)", (double)s_rec[i].total,
                        lag);                                                    /* 0x4ead6c: grid row 5 */
        if (!((float)(unsigned)lag <= fabsf(s_rec[i].total)))
            continue;
        s_lagTime = dt + s_lagTime;
        if (s_lagTime <= 7.5f)
            return;
        logLevel(5, "RACE: distance lag %.2f of %i m for %.2f s: the race is over (0x4eacf0)\n",
                 (double)s_rec[i].total, lag, (double)s_lagTime);
        for (i = 0; i < s_nRec; i++) {
            raceFinishRacer(&s_rec[i]);
            gmpBroadcastMsg(0x25a, s_rec[i].car, 0);
        }
        return;
    }
}

/* @ 0x4ea440  the race's frame (RACE message 3, unless the gmp is idle) */
int raceFrameUpdate(float dt)
{
    float t = 0.0f;
    int i, mode = gsGetMode(), v;
    if (s_startTime > -1e-06f)
        t = raceClock() - s_startTime;
    if (!raceCpValid())
        return 1;
    if (s_nRec < 1)
        return 1;
    for (i = 0; i < s_nRec; i++) {
        RACERREC *r = &s_rec[i];
        if (!r->car)
            continue;
        if (r->car->type != 4)          /* (a network car's state comes from its samples / the host's table) */
            r->state = r->car->state;
        if (mode != 8 && r->state == 1)
            r->raceTime = t;
        if (r->car->type == 4) {        /* 0x4ea4f5: a network car's progress only while it has no remote values */
            if (!r->remote)
                raceProgress(r, dt);
        } else {
            if (r->state == 1) {
                r->lapTime = dt + r->lapTime;
                if (!modeNoCheckpoints())   /* (modern game modes: checkpoints = false, no passes, laps or finish) */
                    racePassCheckpoint(r);
            }
            raceProgress(r, dt);
        }
        if (mode != 8 || !r->remote)
            raceAvgSpeed(r, s_trackLen, mode, gsGetLaps(), g_gameFlags);
    }
    if (mode != 8) {
        raceGaps(s_nRec, s_rec);
        qsort(s_rec, (size_t)s_nRec, sizeof(RACERREC), racerCompare);
        for (i = 0; i < s_nRec; i++) {
            s_rec[i].place = i;
            if (s_rec[i].state == 2)
                s_rec[i].finalPlace = i;
        }
        raceLagTest(dt);                /* 0x4eacf0 (mode 10) */
    }
    if (mode == 7 || mode == 8)
        netRaceTable(t);                /* 0x4ea630: the host's table out / a client's from the host */
    for (i = 0; i < s_nRec; i++) {      /* rebuild only: the log of the placing changes once the race runs */
        int k = s_rec[i].car->index;
        if (k >= 0 && k < 6 && s_placeLogged[k] != i) {
            if (s_startTime > -1e-06f && (s_placeLogged[k] != -1 || s_rec[i].car == racersPlayerCar(0)))
                logLevel(5, "RACE: racer %i (%s) place %i -> %i at %.2f s (lap %i, %.1f m in the lap)\n", k,
                         s_rec[i].car->name, s_placeLogged[k] + 1, i + 1, t, s_rec[i].lap, s_rec[i].lapDist);
            s_placeLogged[k] = i;
        }
    }
    cockpitFeedList(s_nRec, s_rec);     /* 0x4afd60 */
    resultsFeed(s_nRec, s_rec);         /* 0x4c48a0 */
    resultsAid(t);                      /* (rebuild only: test aid) */
    champWinAid(t);                     /* (rebuild only: test aid) */
    for (v = 0; v < viewCount(); v++)
        raceFeedHud(raceFindRacer(racersPlayerCar(v)), v, dt, s_nRec, s_rec);
    return 1;
}

/* ---- the `car_reset` volumes (0x5096e0, 0x481c40, 0x481cd0) ---- */

static MODOBJ *s_zone[16];          /* 0x14ee6fc */
static float s_zoneFilter[16];      /* 0x14ee6bc seconds */
static int s_nZones;                /* 0x14ee73c */

/* @ 0x481c40 (through 0x481df0's list)  the level's EVOLs whose name begins with "car_reset", at most 16.
 * Interim: the original keeps a list of copies of every EVOL of the level's model (0x148167c, made by 0x481df0 at
 * the map's start with each volume's parsed script) and 0x481c40 picks from it by the name's beginning; here the
 * model's tree is walked directly and the map's own objects are kept. */
static MODOBJ *s_lowSig[16];        /* modern: the `car_lowsignal` volumes (the PS2 levels' LowSignalVol) */
static int s_nLowSig;

static int zoneCollect(MODOBJ *o, int msg, void *param)
{
    (void)msg;
    if (o->cls == MOD_EVOL && s_nZones < 16 && !_strnicmp(o->name, "car_reset", 9))
        s_zone[s_nZones++] = o;
    if (o->cls == MOD_EVOL && s_nLowSig < 16 && !_strnicmp(o->name, "car_lowsignal", 13))
        s_lowSig[s_nLowSig++] = o;
    return modForAllChild(o, zoneCollect, param);
}

int lowSignalAt(const float *pos)
{
    int i;
    for (i = 0; i < s_nLowSig; i++)
        if (modpVolIsBelongPoint(s_lowSig[i], pos))
            return 1;
    return 0;
}

/* the volume's script (0x437910: its SCRI child's text) */
static int zoneScript(MODOBJ *o, int msg, void *param)
{
    (void)msg;
    if (o->cls == MOD_SCRI) {
        *(MODOBJ **)param = o;
        return 0;
    }
    return 1;
}

/* @ 0x5096e0  (RACE 0x6b) the `car_reset` volumes and each one's FilterTime: its script's Params / FilterTime in
 * milliseconds, 0.01 s without a script */
void resetZonesLoad(void)
{
    GMMAP *map = gmGetMap();
    int i;
    s_nZones = 0;
    s_nLowSig = 0;
    if (map && map->model)
        modForAllChild(map->model, zoneCollect, NULL);
    if (s_nLowSig)
        logLevel(5, "RACE: %i car_lowsignal volume(s) (modern: the message only)\n", s_nLowSig);
    for (i = 0; i < s_nZones; i++) {
        MODOBJ *scri = NULL;
        INIFILE *ini = NULL;
        int ms = 0;
        s_zoneFilter[i] = 0.01f;
        modForAllChild(s_zone[i], zoneScript, &scri);
        if (scri && ((MODSCRI *)scri)->text && ((MODSCRI *)scri)->size > 0) {
            int n = ((MODSCRI *)scri)->size;
            char *text = (char *)malloc((size_t)n + 1);
            if (text) {
                memcpy(text, ((MODSCRI *)scri)->text, (size_t)n);
                text[n] = 0;
                ini = iniOpenText(text);
                free(text);
            }
        }
        if (!ini) {
            logErr("script for reset volume '%s' not found", s_zone[i]->name);
        } else {
            if (iniGetInt(ini, "Params", "FilterTime", &ms) == -1)
                logErr("bad script for reset volume '%s'", s_zone[i]->name);
            else
                s_zoneFilter[i] = (float)ms * 0.001f;
            free(ini);
        }
        logLevel(5, "RACE: reset volume %i '%s': filter time %.3f s\n", i, s_zone[i]->name, s_zoneFilter[i]);
    }
    logLevel(5, "RACE: %i car_reset volume(s) (0x5096e0)\n", s_nZones);
}

/* @ 0x481cd0 over the `car_reset` volumes: the first one holding the point (modpVolIsBelongPoint), -1: none */
int resetZoneAt(const float *pos)
{
    int i;
    for (i = 0; i < s_nZones; i++)
        if (modpVolIsBelongPoint(s_zone[i], pos))
            return i;
    return -1;
}

static void resetZonesClear(void)
{
    s_nZones = 0;
    s_nLowSig = 0;
}

float resetZoneFilterTime(int i)
{
    return i >= 0 && i < s_nZones ? s_zoneFilter[i] : 0.01f;
}

/* ---- the scripts (the script machine GLEX is src\game\glex.c) ---- */

/* @ 0x4a3c90 (message 0x27e, the race reset of "Race again")  the script `RaceAgain` (0x4e0f30), every sound
 * channel silent (0x4944a0) and the particles' message 0x8d (0x477230). Interim: called by RACE's 0x27e (the
 * rebuild has no GSYS address). */
void raceScriptRaceAgain(void)
{
    raceClockReset();                   /* 0x4a3c90 -> 0x4a0e20 */
    modeRaceAgain();                    /* (modern game modes: the mode's state of a new round) */
    luaEvRaceAgain();                   /* (modern Lua: the scripts' camera, look, sounds ... released) */
    glexStart("RaceAgain");
    sndStopAll();                       /* 0x4944a0 */
    partKillAll();
}

/* rebuild only (the developer mode's `finish` / `win`, src\modern\devmode.c): player 0's racer finishes now, as
 * the last lap's line crossing does it (0x4eab90: 0x4eac40, then the broadcast 0x25a that runs the finish script);
 * win: its record is put ahead of every racer that has not finished, so the place sort gives it the best place
 * left. Interim: the racers that finished before keep their places. 0: not racing. */
int raceDevFinish(int win)
{
    RACERREC *r = raceFindRacer(racersPlayerCar(0));
    int i;
    if (!r || r->state != 1 || !r->car)
        return 0;
    if (win) {
        float best = r->smooth;
        for (i = 0; i < s_nRec; i++)
            if (s_rec[i].state != 2 && s_rec[i].smooth > best)
                best = s_rec[i].smooth;
        r->smooth = r->total = best + 1.0f;
    }
    r->lap = gsGetLaps() > r->lap ? gsGetLaps() : r->lap;
    raceFinishRacer(r);
    gmpBroadcastMsg(0x25a, r->car, 0);
    return 1;
}

/* @ 0x4a5210  (RACE 0x25a, the car that crossed the line) a player's car, and player 0 has finished (split
 * screen: both): the finish script - `ChampionshipWin` in mode 5 on track 9 when that car's record has place 0
 * (0x4a5294: 0x4ea310, + 0x24), else `LevelFinish` (0x4e0f30, src\game\glex.c). */
void raceOnFinish(RACECAR *car)
{
    int mode = gsGetMode();
    const char *script = "LevelFinish";
    const RACERREC *rec;
    if (!car || !isPlayerCar(car))
        return;
    if (!racePlayerFinished(0))
        return;
    if ((mode == 9 || mode == 10) && !racePlayerFinished(1))
        return;
    if (mode == 5 && (rec = raceFindRacer(car)) != NULL && gsGetTrack() == 9 && rec->place == 0)
        script = "ChampionshipWin";
    logLevel(5, "execute finish script %s\n", script);
    luaEvRaceEnd(s_nRec, s_rec);                /* (modern Lua: the scripts' onRaceEnd, once a race) */
    glexStart(script);
}

/* rebuild only (the test aid RCCARSRE_PARKTEST, racers.c): every racing AI car finishes now, as by its last line
 * crossing; the player's race goes on. The number of cars. */
int raceDevFinishAi(void)
{
    int i, n = 0;
    for (i = 0; i < s_nRec; i++)
        if (s_rec[i].car && s_rec[i].car->type == 1 && s_rec[i].state == 1) {
            raceFinishRacer(&s_rec[i]);
            gmpBroadcastMsg(0x25a, s_rec[i].car, 0);
            n++;
        }
    return n;
}

/* rebuild only (modern game modes, rc.mode.finish; not in the original): every racer that has not finished finishes
 * now, as the distance lag's end does it (0x4eacf0: 0x4eac40 and the broadcast 0x25a for each, so the finish script
 * and its results page follow); the finish order is the records' placing order. 0: no records. */
int raceModeFinishAll(void)
{
    int i;
    if (s_nRec < 1)
        return 0;
    for (i = 0; i < s_nRec; i++)
        if (s_rec[i].car && s_rec[i].state != 2) {
            raceFinishRacer(&s_rec[i]);
            gmpBroadcastMsg(0x25a, s_rec[i].car, 0);
        }
    return 1;
}
