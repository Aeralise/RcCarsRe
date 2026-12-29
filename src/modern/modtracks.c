/* Tracks added by mods (modern, not in the original game): see include\modtracks.h. */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mod.h"
#include "gameinfo.h"
#include "luamod.h"
#include "modtracks.h"
#include "tex.h"

/* the tables grow as tracks come (no limit since 2026-12-04; 24 before, 8 before 2026-11-20) */
static MODTRACK *s_track;
static INIFILE **s_ai;
static int *s_aiTried;
static int s_n, s_cap;

/* room for one more track: the three tables doubled (16 first) */
static int room(void)
{
    int cap = s_cap ? s_cap * 2 : 16;
    MODTRACK *t;
    INIFILE **ai;
    int *tried;
    if (s_n < s_cap)
        return 1;
    if (!(t = (MODTRACK *)realloc(s_track, (size_t)cap * sizeof(MODTRACK))))
        return 0;
    s_track = t;
    if (!(ai = (INIFILE **)realloc(s_ai, (size_t)cap * sizeof(INIFILE *))))
        return 0;
    s_ai = ai;
    if (!(tried = (int *)realloc(s_aiTried, (size_t)cap * sizeof(int))))
        return 0;
    s_aiTried = tried;
    memset(s_ai + s_cap, 0, (size_t)(cap - s_cap) * sizeof(INIFILE *));
    memset(s_aiTried + s_cap, 0, (size_t)(cap - s_cap) * sizeof(int));
    s_cap = cap;
    return 1;
}

static void aiFree(int i)
{
    if (s_ai[i])
        free(s_ai[i]);
    s_ai[i] = NULL;
    s_aiTried[i] = 0;
}

int modTrackRegister(const MODTRACK *t)
{
    int i;
    for (i = 0; i < s_n; i++)
        if (!_stricmp(s_track[i].id, t->id))
            break;
    if (i == s_n) {
        if (!room())
            return 0;
        s_ai[i] = NULL, s_aiTried[i] = 0;
        s_n++;
    }
    aiFree(i);
    s_track[i] = *t;
    {   /* the level's database is not listed in the game's own: found by the model's name, as the added cars'
         * (mod.c modExtraModel; gmLoadModel's fallback) */
        char file[64];
        _snprintf(file, sizeof(file) - 1, "RCCarsDB\\%s.sb", t->level);
        file[sizeof(file) - 1] = 0;
        modExtraModel(t->level, file);
    }
    logMsg("Added tracks: the track \"%s\" registered by the mod %s: level %s, picture %s, AI layout %s", t->id, t->owner,
           t->level, t->picture[0] ? t->picture : "(track 1's)", t->ai[0] ? t->ai : "(none: no opponents)");
    return 1;
}

void modTrackUnregisterOwner(const char *owner, int zip)
{
    int i, n = 0;
    for (i = 0; i < s_n; i++) {
        if (s_track[i].ownerZip == zip && !_stricmp(s_track[i].owner, owner)) {
            aiFree(i);
            continue;
        }
        if (n != i) {
            s_track[n] = s_track[i];
            s_ai[n] = s_ai[i], s_aiTried[n] = s_aiTried[i];
            s_ai[i] = NULL, s_aiTried[i] = 0;
        }
        n++;
    }
    s_n = n;
}

int modTrackCount(void)
{
    return s_n;
}

int modTrackValid(int track)
{
    return track >= MODTRACK_FIRST && track < MODTRACK_FIRST + s_n;
}

const char *modTrackId(int track)
{
    return modTrackValid(track) ? s_track[track - MODTRACK_FIRST].id : "";
}

int modTrackFind(const char *id)
{
    int i;
    for (i = 0; id && i < s_n; i++)
        if (!_stricmp(s_track[i].id, id))
            return MODTRACK_FIRST + i;
    return -1;
}

static void text(const char (*t)[64], char *out, int size)
{
    const char *s = t[luaLangIndex()];
    if (!s[0])
        s = t[0];
    luaTextToGame(s, out, size);
}

int modTrackInfo(int track, char *name, char *shortName, char *text1, char *text2, char *text3)
{
    const MODTRACK *t;
    if (!modTrackValid(track))
        return 0;
    t = &s_track[track - MODTRACK_FIRST];
    if (name)
        text(t->name, name, 0x20);
    if (shortName)
        lstrcpynA(shortName, t->level, 0x20);
    if (text1) {
        const char *s = t->desc[luaLangIndex()];
        luaTextToGame(s[0] ? s : t->desc[0], text1, 0x100);
    }
    if (text2)
        text2[0] = 0;
    if (text3)
        text3[0] = 0;
    return 1;
}

/* a mod's picture by its name: a texture of the game's list made for it when the mod has the file (the shot lists,
 * gmrshot.c gmrShotListAdd, find their pictures with texFind, which knows only the textures the game listed; the
 * user saw the first track's picture and none of the mod's) */
static void pictureTexture(const char *name)
{
    TEXTURE *t;
    if (!name || !name[0] || texFind(name) || !texFindFile(name, NULL))
        return;
    if ((t = texCreate(name, 3, 0)) != NULL)
        logLevel(5, "Added tracks: picture %s made a texture of the mod's file\n", name);
}

int modTrackMap(int track, char *picture, float *world, float *pic)
{
    const MODTRACK *t;
    if (!modTrackValid(track))
        return 0;
    t = &s_track[track - MODTRACK_FIRST];
    if (!t->map[0])
        return 0;
    lstrcpynA(picture, t->map, 32);
    pictureTexture(t->map);
    memcpy(world, t->mapWorld, sizeof(t->mapWorld));
    memcpy(pic, t->mapPic, sizeof(t->mapPic));
    return 1;
}

/* the game's shot numbers for an added track: -1 the loading screen's big picture, 0 the selection picture (also
 * the loading screen's first small one), 1 .. 4 its further small ones; what the mod left out is the picture */
int modTrackShotName(int track, int shot, char *out)
{
    const MODTRACK *t;
    const char *name;
    if (!modTrackValid(track))
        return 0;
    t = &s_track[track - MODTRACK_FIRST];
    if (!t->picture[0])
        return trackShotName(0, shot, out);
    if (shot < -1 || shot > 4)
        return 0;
    name = shot == -1 ? t->loading : shot == 0 ? t->picture : t->shot[shot - 1];
    if (out) {
        lstrcpyA(out, name[0] ? name : t->picture);
        pictureTexture(out);
    }
    return 5;
}

INIFILE *modTrackAiIni(int track, INIFILE *game)
{
    int i = track - MODTRACK_FIRST;
    char path[MAX_PATH];
    if (!modTrackValid(track) || !s_track[i].ai[0])
        return game;
    if (!s_aiTried[i]) {
        s_aiTried[i] = 1;
        if (pathScript(s_track[i].ai, path))
            s_ai[i] = iniOpen(path);
        if (!s_ai[i])
            logErr("Added tracks: %s: the AI layout script Scripts\\%s can't be read, track 1's opponents race", s_track[i].id,
                   s_track[i].ai);
    }
    return s_ai[i] ? s_ai[i] : game;
}

int modTrackAiSect(int track)
{
    int i = track - MODTRACK_FIRST;
    if (!modTrackValid(track))
        return track + 1;
    /* its own script's AIRace1; without a script AIRace0, which no script has: no opponents, and the player
     * starts at the level's `Player` instance */
    return s_track[i].ai[0] && modTrackAiIni(track, NULL) ? 1 : 0;
}
