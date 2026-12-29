/* Tracks added by mods (modern, not in the original game; src\modern\modtracks.c, Lua API 1.10 rc.registerTrack).
 * The game has ten tracks, 0 .. 9; an added track is track 10 + n for the code that takes a track's number: its
 * texts, its level's name, its selection and loading pictures and its opponents come from the mod's entry, in the game's own
 * formats (a level database RCCarsDB\<level>.sb, an AI layout script like Scripts\AIlayouts.ini with the section
 * AIRace1 and the AIPlayer sections, recorded car profiles in CarProfiles\). Added tracks are offered by the Quick
 * race page and (since 2026-12-10) the Ghost race page, its Multicar records in Saves\GhostRecords\Mods\<id>\;
 * no records, statistics or prices are kept for them. Without mods nothing changes. */
#ifndef MODTRACKS_H
#define MODTRACKS_H

#include "gm.h"

/* (no limit on their number since 2026-12-04: 24 before, 8 before 2026-11-20; the Quick race page's lists grow too) */
#define MODTRACK_FIRST 10

typedef struct MODTRACK {
    char id[32];
    char name[4][64];               /* UTF-8 by language (en, hu, ru, pl); "" missing */
    char desc[4][256];
    char level[32];                 /* the level's name: RCCarsDB\<level>.sb */
    char picture[32];               /* the selection picture (the Quick race page; the game's shot 0): a texture's
                                     * name ("": track 1's pictures everywhere) */
    char loading[32];               /* the loading screen's big picture (the game's shot "_L"; "": the picture) */
    char shot[4][32];               /* the loading screen's further small pictures (shots 1 .. 4; "": the picture) */
    char ai[128];                   /* the AI layout script's file name in Scripts\ ("": no opponents, the player
                                     * starts at the level's `Player` instance) */
    char owner[260];                /* the mod (modfs's name) and whether it is a zip */
    int ownerZip;
    char map[32];                   /* (Lua API 1.14) the race screen's map picture ("": no map) */
    float mapWorld[6], mapPic[6];   /* its three reference points: world x, z and picture u, v (0 .. 1) */
} MODTRACK;

int modTrackRegister(const MODTRACK *t);            /* 1 ok (a track of the same id is replaced) */
void modTrackUnregisterOwner(const char *owner, int zip);
int modTrackCount(void);
int modTrackValid(int track);                       /* track is an added track's number */
int modTrackFind(const char *id);                   /* its number (10 ..), -1 none */
const char *modTrackId(int track);                  /* (2026-12-04, the network's 'MTRK') its id, "" none */
/* gameinfo.c's trackInfo / trackShotName for an added track (the texts in the game's code page) */
int modTrackInfo(int track, char *name, char *shortName, char *text1, char *text2, char *text3);
int modTrackShotName(int track, int shot, char *out);
/* maprace.c: an added track's map picture and reference points (world x, z / picture u, v); 0: none */
int modTrackMap(int track, char *picture, float *world, float *pic);
/* racers.c: the AI layout script and the number of its AIRace section for a track: the game's (AIRace<track + 1>
 * of Scripts\AIlayouts.ini) for 0 .. 9; an added track's own script, section AIRace1; without a script the
 * section AIRace0, which does not exist (no opponents) */
INIFILE *modTrackAiIni(int track, INIFILE *game);
int modTrackAiSect(int track);

#endif
