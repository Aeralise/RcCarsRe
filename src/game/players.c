/* The player profiles (0x4e75c0 - 0x4e8f60): the table of up to 20 players read at _GM_INIT_CLASSES_USER, the
 * current one, making / deleting a player, the rank. The file format (reader 0x4e78b0, writer 0x4e7fe0) is in
 * plrfile.c.
 *
 * Saves (rebuild, the user's decision): the profiles are read and written only in the rebuild's own folder
 * <exe dir>\Saves\Players (src\game\saves.c) instead of the PlayerPath folders; at the first start the game's own
 * profiles are copied there (read only). Everything else is the original's: the first player (string 0x9e3b) is
 * made when there is none, the current player is saved whenever the main menu comes up (0x4ca070 -> 0x4e7fe0). */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "tio.h"
#include "csi.h"
#include "players.h"
#include "faces.h"
#include "race.h"
#include "saves.h"
#include "modcars.h"

#define PLR_MAX 20

#ifdef _M_IX86
typedef char plr_check_size[sizeof(PLAYER) == 0x27f8 ? 1 : -1];
#endif

static PLAYER *s_players[PLR_MAX];  /* 0x14acab0 */
static int s_count;                 /* 0x14acb00 */
static PLAYER *s_current;           /* 0x14acaac */

/* ---- the game system's current choices (GSYS globals) ---- */

static int s_car;                   /* 0x149af6c */
static int s_track;                 /* 0x149af5c */
static int s_value;                 /* 0x149afb8 */
static int s_mode;                  /* 0x149afb4 */
static int s_laps;                  /* 0x149af54 */

void gsSetCar(int car) { s_car = car; }
int gsGetCar(void) { return s_car; }
void gsSetTrack(int track) { s_track = track; }
int gsGetTrack(void) { return s_track; }
void gsSetValue(int v) { s_value = v; }
int gsGetValue(void) { return s_value; }
void gsSetMode(int mode) { s_mode = mode; }
int gsGetMode(void) { return s_mode; }
void gsSetLaps(int laps) { s_laps = laps; }

/* ---- the split screen's two players (config section TwoPlayers, 0x4a4e50 .. 0x4a5170) ---- */

static int s_twoCar[2];             /* 0x149af70 car1, 0x149af74 car2 */
static int s_twoParts[2][4];        /* 0x149af90 boost1, reson1, tires1, skin1; 0x149afa0 the same of player 2 */
static const char *const s_twoKeys[2][5] = {{"car1", "boost1", "reson1", "tires1", "skin1"},
                                            {"car2", "boost2", "reson2", "tires2", "skin2"}};

/* @ 0x4a4e50  the two players' cars and parts from the config (a missing key keeps its value) */
int gs2Load(void)
{
    int p, k;
    for (p = 0; p < 2; p++)
        cfgGetInt("TwoPlayers", s_twoKeys[p][0], &s_twoCar[p]);
    for (k = 0; k < 4; k++)
        for (p = 0; p < 2; p++)
            cfgGetInt("TwoPlayers", s_twoKeys[p][k + 1], &s_twoParts[p][k]);
    return 1;
}

/* @ 0x4a4f40  ... and back into the config (RCCars.crs: the rebuild's Saves\RCCars.crs) */
int gs2Save(void)
{
    int p, k;
    for (p = 0; p < 2; p++)
        cfgSetInt("TwoPlayers", s_twoKeys[p][0], s_twoCar[p]);
    for (k = 0; k < 4; k++)
        for (p = 0; p < 2; p++)
            cfgSetInt("TwoPlayers", s_twoKeys[p][k + 1], s_twoParts[p][k]);
    return 1;
}

/* @ 0x4a5040  player 0 / 1's car (0 .. 2) */
int gs2SetCar(int player, int car)
{
    if ((player != 0 && player != 1) || car < 0 || car > 2)
        return 0;
    s_twoCar[player] = car;
    return 1;
}

/* @ 0x4a5070 */
int gs2GetCar(int player)
{
    return player == 0 || player == 1 ? s_twoCar[player] : 0;
}

/* @ 0x4a5090  part k (0 booster, 1 resonator, 2 tires, 3 skin) of player 0 / 1, 0 .. 3 */
int gs2SetPart(int player, int k, int v)
{
    if ((player != 0 && player != 1) || k < 0 || k >= 4 || v < 0 || v > 3)
        return 0;
    s_twoParts[player][k] = v;
    return 1;
}

/* @ 0x4a50d0 */
int gs2GetPart(int player, int k)
{
    return (player == 0 || player == 1) && k >= 0 && k < 4 ? s_twoParts[player][k] : 0;
}

/* @ 0x4a5100  the race type TwoPlayers/lagType (2 fixed laps, else the distance lag) and its value (fixedNLaps or
 * lagMetre) */
int gs2GetRaceType(int *value)
{
    int type = 0;
    if (!value)
        return 0;
    *value = 0;
    cfgGetInt("TwoPlayers", "lagType", &type);
    cfgGetInt("TwoPlayers", type == 2 ? "fixedNLaps" : "lagMetre", value);
    return type;
}

/* @ 0x4a5170 */
int gs2SetRaceType(int type, int value)
{
    cfgSetInt("TwoPlayers", type == 2 ? "fixedNLaps" : "lagMetre", value);
    cfgSetInt("TwoPlayers", "lagType", type == 2 ? 2 : 1);
    return 1;
}

/* @ 0x4a4cd0  the laps of a race in the current mode */
int gsGetLaps(void)
{
    switch (s_mode) {
    case 0:
    case 5:
        return 5;
    case 1:
    case 7:
    case 8:
    case 9:
        return s_laps;
    case 2:
    case 3:
        return 0x13;
    case 4:
        return 3;
    case 6:
        return 2;
    case 10:
        return 0x7fffffff;
    }
    return 1;
}

/* 0x4e5ae0(1): a copy of the default system face (NULL when there is none) */
csiPICTURE *plrDefaultFace(void)
{
    const csiPICTURE *f = faceDefault();
    return f ? csiDuplicateImage(f) : NULL;
}

/* @ 0x4e8490  a new player's money (championship.ini Common / DefaultCash), score 0, the cars Car<i> / IsEnabled
 * gives, track 0 (the tracks' records are kept: the championship's "New championship" 0x4be432 calls it too). The
 * original leaves IsEnabled's local as it was when the key is missing; 0 here. */
int plrInitNew(PLAYER *p)
{
    char sect[0x20];
    int i, on;
    if (!p)
        return 0;
    if (iniGetInt(g_champIni, "Common", "DefaultCash", &p->points) != 1)
        return 0;
    p->score = 0;
    for (i = 0; i < 3; i++) {
        on = 0;
        sprintf(sect, "Car%i", i + 1);
        iniGetInt(g_champIni, sect, "IsEnabled", &on);
        plrCarClear(&p->cars[i], on);
    }
    p->track = 0;
    modGarageReset(p);              /* (modern, Lua API 1.15: the added cars it bought in the garage go too) */
    return 1;
}

/* @ 0x4e7dd0  a new player of that name and face (NULL: a copy of the default system face), added to the table;
 * its file is <folder>\<name>.scp with every character of the name that is not a letter or a digit replaced by a
 * random digit. Not written yet (the caller saves it). Rebuild: the folder is Saves\Players instead of the first
 * PlayerPath folder. */
PLAYER *plrCreate(const char *name, csiPICTURE *face)
{
    char file[0x104], path[MAX_PATH];
    const char *dir;
    PLAYER *p;
    int i;
    if (s_count > 0x13)
        return NULL;
    if (!(dir = savesPlayersDir()))
        return NULL;
    if (!(p = (PLAYER *)memCalloc(1, sizeof(PLAYER))))
        return NULL;
    lstrcpynA(p->name, name, sizeof(p->name));
    lstrcpynA(p->name2, name, sizeof(p->name2));
    p->value27e4 = 0;
    memset(file, 0, sizeof(file));
    for (i = 0; name[i] && i < (int)sizeof(file) - 1; i++) {
        char c = (char)(name[i] & 0x7f);
        file[i] = c;
        if (!isalnum((unsigned char)c))
            file[i] = (char)('0' - (int)((float)rand() * 3.051851e-05f * -9.0f));
    }
    _snprintf(path, sizeof(path) - 1, "%s\\%s.scp", dir, file);
    path[sizeof(path) - 1] = 0;
    lstrcpynA(p->path, path, sizeof(p->path));
    if (!plrInitNew(p)) {
        memFree(p);
        return NULL;
    }
    if (!face)
        face = plrDefaultFace();
    p->face = face;
    if (!face) {
        memFree(p);
        return NULL;
    }
    p->time = 0.0f;
    p->track = 0;
    p->car = 0;
    p->laps = 3;
    p->value27e0 = 0;
    for (i = 0; i < 10; i++)
        plrTrackClear(&p->tracks[i], 1);
    s_players[s_count++] = p;
    return p;
}

/* @ 0x4e75c0  every profile of the save folder (the original: of the PlayerPath folders); none: the first player
 * (string 0x9e3b) is made and written, else the start fails with the message box 0x193 / 0x194. The original also
 * creates the player console commands ('&CMD' 0x4e5eb0, 0x4e6480, 0x4e6060, 0x4e6160, 0x4e65b0, 0x4e66b0): they
 * come with the console. */
int plrLoadAll(void)
{
    char mask[MAX_PATH], path[MAX_PATH], text[0x100];
    PLATFINDDATA fd;
    const char *dir;
    HANDLE f;
    savesMigratePlayers();
    dir = savesPlayersDir();
    _snprintf(mask, sizeof(mask) - 1, "%s\\*.scp", dir);
    mask[sizeof(mask) - 1] = 0;
    f = platFindFirst(mask, &fd);
    if (f != PLAT_FIND_NONE) {
        do {
            _snprintf(path, sizeof(path) - 1, "%s\\%s", dir, fd.cFileName);
            path[sizeof(path) - 1] = 0;
            if (s_count >= PLR_MAX)     /* (the original has no limit here: a 21st profile overwrites 0x14acb00) */
                break;
            s_players[s_count] = plrLoadFile(path);
            if (s_players[s_count]) {
                logLevel(5, "players: %s (%s)\n", s_players[s_count]->name, path);
                s_count++;
            }
        } while (platFindNext(f, &fd));
        platFindClose(f);
    }
    if (!s_count) {
        PLAYER *p;
        crsGetString(NULL, 0x9e3b, text, sizeof(text));
        p = plrCreate(text, NULL);
        if (!s_players[0]) {
            crsGetString(NULL, 0x193, text, sizeof(text));
            platErrorBoxGame(text);     /* MessageBoxA(g_hWnd, text, NULL, MB_ICONHAND) */
            return 0;
        }
        if (!plrSaveFile(p->path, p)) {
            crsGetString(NULL, 0x194, text, sizeof(text));
            platErrorBoxGame(text);
            return 0;
        }
        logLevel(2, "players: no profile, the first one \"%s\" made (%s)\n", p->name, p->path);
    }
    return 1;
}

/* @ 0x4e7850 */
void plrFreeAll(void)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (s_players[i]) {
            if (s_players[i]->face)
                csiDestroyImage(s_players[i]->face);
            memFree(s_players[i]);
            s_players[i] = NULL;
        }
    s_count = 0;
    s_current = NULL;
}

/* @ 0x4e8560 */
PLAYER *plrFind(const char *name)
{
    int i;
    if (!name || !*name)
        return NULL;
    for (i = 0; i < s_count; i++)
        if (!_stricmp(s_players[i]->name, name))
            return s_players[i];
    return NULL;
}

/* @ 0x4e8540 */
PLAYER *plrGet(int index)
{
    return index >= 0 && index < s_count ? s_players[index] : NULL;
}

/* 0x14acb00 */
int plrCount(void)
{
    return s_count;
}

/* @ 0x4e83c0  deletes the named player and its file (not the last player, not the current one) */
int plrDelete(const char *name)
{
    PLAYER *p;
    int i;
    if (!name || !*name || s_count == 1)
        return 0;
    for (i = 0; i < s_count; i++) {
        if (_stricmp(s_players[i]->name, name))
            continue;
        p = s_players[i];
        if (!p || p == plrGetCurrent())
            return 0;
        if (!savesMayWrite(p->path)) {  /* rebuild: never outside the Saves folder */
            logLevel(2, "players: %s not deleted (outside the Saves folder)\n", p->path);
            return 0;
        }
        if (!platDeleteFile(p->path))
            return 0;
        logLevel(2, "players: %s deleted (%s)\n", p->name, p->path);
        modGarageDelete(p);         /* (modern, Lua API 1.15: its Saves\ModCars file) */
        if (p->face)
            csiDestroyImage(p->face);
        memFree(p);
        if (i < s_count - 1)
            memmove(&s_players[i], &s_players[i + 1], (size_t)(s_count - 1 - i) * sizeof(PLAYER *));
        s_count--;
        return 1;
    }
    return 0;
}

/* @ 0x4e85b0  the current player: its face into *DefaultPlayer (0x4e5c00) and its last choices */
void plrSetCurrent(PLAYER *p)
{
    s_current = p;
    if (p)
        faceSetPlayer(p->face);
    if (p) {
        gsSetTrack(p->track);
        gsSetCar(p->car);
        gsSetLaps(p->laps);
        gsSetValue(p->value27e0);
    }
}

/* @ 0x4e8600 */
PLAYER *plrGetCurrent(void)
{
    return s_current;
}

/* @ 0x4e8740  the rank by the score (game strings 0x9e66 .. 0x9e6f) */
const char *plrRankName(const PLAYER *p)
{
    static char buf[0x100];
    unsigned id;
    int i, tracks = 0;
    if (!p)
        return "";
    for (i = 0; i < 10; i++)
        if (p->tracks[i].races_ > 0)
            tracks++;
    if (p->score < 50 && p->points < 50 && tracks > 1)
        id = 0x9e66;
    else if (p->score < 100)
        id = 0x9e67;
    else if (p->score < 250)
        id = 0x9e68;
    else if (p->score < 500)
        id = 0x9e69;
    else if (p->score < 1000)
        id = 0x9e6a;
    else if (p->score < 2000)
        id = 0x9e6b;
    else if (p->score < 4000)
        id = 0x9e6c;
    else if (p->score < 7000)
        id = 0x9e6d;
    else
        id = 0x9e6e + (p->score > 9999);
    crsGetString(NULL, id, buf, sizeof(buf));
    return buf;
}

/* @ 0x4e7fe0 (with its own path) */
int plrSave(PLAYER *p)
{
    int ok;
    if (!p)
        return 0;
    ok = plrSaveFile(NULL, p);
    logLevel(5, "players: %s %s\n", p->path, ok ? "saved" : "NOT saved");
    return ok;
}
