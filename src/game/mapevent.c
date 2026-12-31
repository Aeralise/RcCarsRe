/* The game's hooks of the map loading and unloading (gmMapEvent 0x4dfc10, called by 'GLOA' and 'GUNL'): the
 * menus' textures off and the track's choice before a level loads, the race's loading screen (the track's shots,
 * its name and the progress bar, table 0x570be0), the level's checks after it loaded, the race screen when it is
 * done, and the way back to the menus after the unloading.
 * Codes: 0 before, 1 show the loading screen, 2 every frame, 3 after the level loaded, 4 after its environment,
 * 5 the map's setup, 6 hide the loading screen, 7 complete, 8 failed, 9 draw; 10 the unloading starts, 0xb its
 * steps, 0xc draw, 0xe at its end, 0xf / 0x10 the menus. Returns 1 go on, 0 failed, -1 again next frame.
 * The level's extras ('GLEX') and its entry script (0x4e0f30) answer through raceScriptStart (glex.c), the 3D
 * sound switch is sndSet3D. Not rebuilt: the race's video mode (VideoRace; the rebuilt renderer keeps its one
 * resolution, so only the hardware reload), the input devices' race mode (0x49b310(0xb, 1)) and the network modes'
 * session check every frame. */
#include <string.h>
#include "modtracks.h"
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "rhw.h"
#include "font.h"
#include "mod.h"
#include "gamefont.h"
#include "gameinfo.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "gmr.h"
#include "gmload.h"
#include "players.h"
#include "race.h"
#include "racelogic.h"
#include "gmnet.h"
#include "snd.h"

enum {                              /* the items of the loading screen */
    LI_PICTURE,                     /* a picture by name (only "Desktop"), opaque */
    LI_TRACK,                       /* the track's large shot ("shot_<track>_L") */
    LI_RULE,                        /* a rule under the rectangle */
    LI_SHOT,                        /* the track's next shot (0 .. 3) */
    LI_PROGRESS,                    /* the progress bar's place; the bar shown */
    LI_NAME,                        /* the track's name */
    LI_LOADING,                     /* "Loading..." while the bar shows */
    LI_END
};

typedef struct LOADITEM {           /* 0x18 bytes */
    int kind;
    float rect[4];
    TEXTURE *tex;                   /* +0x14 */
} LOADITEM;

static LOADITEM s_items[] = {       /* 0x570be0 */
    {LI_PICTURE, {0.0f, 0.0f, 1.0f, 1.0f}, NULL},
    {LI_TRACK, {0.2f, 0.0f, 0.84f, 0.85333335f}, NULL},
    {LI_RULE, {0.05375f, 0.0f, 0.93375f, 0.09f}, NULL},
    {LI_RULE, {0.05375f, 0.0f, 0.93375f, 0.75833333f}, NULL},
    {LI_SHOT, {0.0025f, 0.05f, 0.3225f, 0.47666666f}, NULL},
    {LI_SHOT, {0.6775f, 0.05f, 0.9975f, 0.47666666f}, NULL},
    {LI_SHOT, {0.0025f, 0.365f, 0.3225f, 0.79166669f}, NULL},
    {LI_SHOT, {0.6775f, 0.365f, 0.9975f, 0.79166669f}, NULL},
    {LI_PROGRESS, {0.04125f, 0.91166669f, 0.95875f, 0.955f}, NULL},
    {LI_NAME, {0.0f, 0.0f, 1.0f, 0.74666667f}, NULL},
    {LI_LOADING, {0.0f, 0.0f, 1.0f, 0.90333331f}, NULL},
    {LI_END, {0.0f, 0.0f, 1.0f, 1.0f}, NULL},
};

static int s_progress;              /* 0x570d00 the loading's percent */
static int s_videoSet;              /* 0x14ab4cc the race's video mode is set */
static int s_unloadStep;            /* 0x14ab4c8 */
static GMPGROUP *s_raceScreen;      /* 0x148fe18 */

/* the race screen (0x148fe18; NULL when none is pushed) */
GMPGROUP *gmRaceScreen(void)
{
    return s_raceScreen;
}

/* the track of the level's name (short names, game strings 0x9c72 ..), or 10 */
static int trackOfLevel(const char *name)
{
    char shortName[0x40];
    int i;
    if (gsGetTrack() > 9 && trackInfo(gsGetTrack(), NULL, shortName, NULL, NULL, NULL) && !_stricmp(shortName, name))
        return gsGetTrack();        /* (modern: a mod's added track keeps its number, also on one of the game's levels) */
    for (i = 0; i < 10; i++) {
        trackInfo(i, NULL, shortName, NULL, NULL, NULL);
        if (!_stricmp(shortName, name))
            break;
    }
    return i;
}

static void setTrack(int track)
{
    if (gsGetTrack() != track) {
        logMsg("Map codes diff: changed from %i to %i", gsGetTrack(), track);
        gsSetTrack(track);
    }
}

static void freePictures(void)
{
    int i;
    for (i = 0; s_items[i].kind != LI_END; i++)
        if (s_items[i].tex) {
            texDestroy(s_items[i].tex);
            s_items[i].tex = NULL;
        }
}

/* @ 0x4dfaf0  a GLTX id goes: the faces' layers with it are removed, the higher ids move down */
static int dropTexId(MODOBJ *o, int msg, void *param)
{
    int id = *(const int *)param, f, l;
    MODFACE *face;
    (void)msg;
    if (o->cls == MOD_MESH) {
        for (f = 0; f < ((MODMESH *)o)->nFaces; f++) {
            face = &((MODMESH *)o)->faces[f];
            for (l = 0; l < face->nLayers; l++) {
                if (face->layers[l].tex == id) {
                    memFree(face->layers[l].uv);
                    if (l < face->nLayers - 1)
                        memmove(&face->layers[l], &face->layers[l + 1],
                                (size_t)(face->nLayers - l - 1) * sizeof(MODLAYER));
                    face->nLayers--;
                    l--;
                } else if ((unsigned)face->layers[l].tex > (unsigned)id)
                    face->layers[l].tex--;
            }
        }
    } else if (o->cls == MOD_GLTX && (unsigned)o->id > (unsigned)id)
        o->id--;
    return modForAllChild(o, dropTexId, param);
}

/* @ 0x4dfab0  the low render quality: the GLTX objects marked 0x1000 (the high quality ones) go with their layers */
static int dropHighQuality(MODOBJ *o, int msg, void *param)
{
    (void)msg;
    if (o->cls == MOD_GLTX && (o->flags10 & 0x1000)) {
        modForAllChild((MODOBJ *)param, dropTexId, &o->id);
        modDestroy(o);
        return -1;
    }
    return 1;
}

/* @ 0x4e0870  the unloading's own steps: the menus' video mode back, then every texture again */
static int unloadStep(void)
{
    if (gmpFindAddress(GMP_FOURCC('G', 'L', 'O', 'A'), 0))
        return 1;
    switch (s_unloadStep) {
    case 0:
        s_unloadStep = 1;
        return -1;
    case 1:
        if (s_videoSet) {
            s_videoSet = 0;
            /* 0x4a6be0: the menus' video settings into the RHW variables; the rebuilt renderer keeps its one
             * resolution, so only the hardware reload */
            gmHardware(0);
            s_unloadStep++;
            return -1;
        }
        break;
    case 2:
        if (gmHwBusy())
            return -1;
        s_unloadStep++;
        return -1;
    case 3:
        s_unloadStep = 4;
        return -1;
    case 4:
        texLoadAll(NULL, 0);
        break;
    case 5:
        return 1;
    default:
        return -1;
    }
    s_unloadStep++;
    return -1;
}

/* code 1 after the video mode: the loading screen's pictures, the progress bar */
static void showLoading(void)
{
    char name[0x40];
    int i, shot = 0;
    for (i = 0; s_items[i].kind != LI_END; i++) {
        switch (s_items[i].kind) {
        case LI_PICTURE:
            s_items[i].tex = texCreate("Desktop", 3, TEXF_FROM_END);
            break;
        case LI_TRACK:
            trackShotName(gsGetTrack(), -1, name);
            s_items[i].tex = texCreate(name, 3, TEXF_FROM_END);
            break;
        case LI_SHOT:
            trackShotName(gsGetTrack(), shot++, name);
            s_items[i].tex = texCreate(name, 3, TEXF_FROM_END);
            break;
        case LI_PROGRESS:
            gmpSetRect(g_raceProgress, s_items[i].rect);
            gmpShowAddress(g_raceProgress, 1);
            break;
        }
        if (s_items[i].tex)
            texLoad(s_items[i].tex, NULL);
    }
}

/* code 9: the loading screen */
static void drawLoading(void)
{
    char name[0x40];
    float r[4];
    int i;
    gmrProgressSet(g_raceProgress, s_progress);
    if (!s_items[0].tex)
        return;
    for (i = 0; s_items[i].kind != LI_END; i++) {
        switch (s_items[i].kind) {
        case LI_PICTURE:
            if (s_items[i].tex)
                r2dSprite(s_items[i].rect, s_items[i].tex, 0xffffffffu, 0, NULL);
            break;
        case LI_TRACK:
        case LI_SHOT:
            if (s_items[i].tex)
                r2dSprite(s_items[i].rect, s_items[i].tex, 0xffffffffu, 4, NULL);
            break;
        case LI_RULE:
            gmrRule(s_items[i].rect, 0xffffffffu, 2, 0x400000);
            break;
        case LI_NAME:
            name[0] = 0;
            trackInfo(gsGetTrack(), name, NULL, NULL, NULL, NULL);
            r2dToScreen(s_items[i].rect, r);
            fontDrawTextF(g_fontSmash26, name, r, FONT_PROP | FONT_HCENTER | FONT_BOTTOM, 0xffffffffu);
            break;
        case LI_LOADING:
            if (g_raceProgress && g_raceProgress->magic == GMP_MAGIC && (g_raceProgress->flags & GMPA_VISIBLE)) {
                r2dToScreen(s_items[i].rect, r);
                fontDrawTextF(g_fontSmash26, crsConvertPtr(0xa3c0), r, FONT_PROP | FONT_HCENTER | FONT_BOTTOM,
                              0xffffffffu);
            }
            break;
        }
    }
}

/* code 3: the level's checks after it loaded */
static int afterLoad(void)
{
    GMMAP *map = gmGetMap();
    int v, track;
    if (cfgGetInt("Video", "RenderQual", &v) && v == 0)
        modForAllChild(map->model, dropHighQuality, map->model);
    track = trackOfLevel(map->model->name);
    if (track == 10 && !modTrackValid(track))   /* (modern: 10 is also the first added track's number) */
        logErr("Map is not compatible with level");
    else
        setTrack(track);
    /* the level's extras ('GLEX', message 600 with the model: its scripts, cameras and markers; interim: glex.c
     * looks them up in the model itself) and the entry script (0x4e0f30: the map's entry, src\game\glex.c) must
     * both answer 1, else the load fails */
    return raceScriptStart();
}

/* @ 0x4e0930  after a race: the main menu, which opens the screen of the mode that raced (message 0x89) */
static void menuAfterRace(void)
{
    int car = gsGetCar(), mode = gsGetMode();
    GMPGROUP *g = gmpPushScreen(gmrDialogProc, (void *)menuMainProc, 6);
    switch (mode) {
    case 1:
        gmpGroupSendMsg(g, 0x89, (void *)menuQuickProc, NULL);
        break;
    case 2:
    case 3:                                     /* the ghost race 0x4d3100 (the car again) */
        gsSetCar(car);
        gmpGroupSendMsg(g, 0x89, (void *)menuGhostProc, NULL);
        break;
    case 4:
    case 5:                                     /* the championship 0x4be260, or the champion's screen 0x4c14b0
                                                 * when 0x14a43c8 is set (raceresults.c; menuchampwin.c) */
        gmpGroupSendMsg(g, 0x89, g_champion ? (void *)menuChampWinProc : (void *)menuChampProc, NULL);
        break;
    case 7:
    case 8:                                     /* the network screens: Multiplayer 0x4cda30, Join 0x4cfa60 / Create
                                                 * 0x4ce4e0, the lobby 0x4d9bb0 (src\game\menunet.c) */
        gmpGroupSendMsg(g, 0x89, (void *)menuMultiProc, NULL);
        gmpPushScreen(gmrDialogProc, mode == 8 ? (void *)menuNetJoinProc : (void *)menuNetCreateProc, 6);
        gmpPushScreen(gmrDialogProc, (void *)menuNetLobbyProc, 6);
        break;
    case 9:
    case 10:                                    /* the split screen: Multiplayer 0x4cda30, then Two players 0x4d8e30
                                                 * (src\game\menumulti.c) */
        gmpGroupSendMsg(g, 0x89, (void *)menuMultiProc, NULL);
        gmpPushScreen(gmrDialogProc, (void *)menuTwoPlayersProc, 6);
        break;
    }
}

/* @ 0x4dfc10 */
int gmMapEvent(int code)
{
    int r, track;
    switch (code) {
    case 0:                                     /* before: the menus' textures off, the level's track */
        if (gmHwBusy())
            return -1;
        g_gameFlags &= ~0x200u;
        gmrUnloadInterface();
        sndSet3D(gsGetMode() != 9 && gsGetMode() != 10);  /* 0x495980: DirectSound 3D, not in the split screen
                                                             * modes 9 / 10 (src\sound\snd.c) */
        track = trackOfLevel(gmGetMap()->name);
        if (track < 10)
            setTrack(track);
        /* 0x49b310(0xb, 1) on the input devices (0x1490234): not rebuilt, gmsiSetMode(2) has set the race's controls */
        return 1;
    case 1:                                     /* the loading screen */
        if (!s_videoSet) {
            /* the race's video mode (VideoRace XResolution / YResolution, Video VIDEO_RunInWindow into the RHW
             * variables): the rebuilt renderer keeps its one resolution, so only the hardware reload */
            gmHardware(0);
            s_videoSet = 1;
            return -1;
        }
        if (gmHwBusy())
            return -1;
        if (!g_devMode)
            showLoading();
        return 1;
    case 2:                                     /* every frame (the network modes 7 / 8 check the session) */
        if (!g_devMode)
            s_progress = gmLoadProgress();
        return 1;
    case 3:
        return afterLoad();
    case 4:
        return 1;
    case 5:                                     /* the map's setup by the race */
        return gmpSendMsgId(GMP_FOURCC('R', 'A', 'C', 'E'), 0, 0x260, NULL, NULL) != 0;
    case 6:
        gmpShowAddress(g_raceProgress, 0);
        return 1;
    case 7:                                     /* complete: the race screen */
        freePictures();
        gmpShowAddress(g_raceProgress, 0);
        g_gameFlags |= 0x20;
        s_raceScreen = gmpPushScreen(raceScreenProc, NULL, 2);
        return 1;
    case 8:                                     /* failed */
        freePictures();
        gmpShowAddress(g_raceProgress, 0);
        g_gameFlags &= ~0x1c0u;
        return 1;
    case 9:
        drawLoading();
        return 1;
    case 10:                                    /* the unloading starts: the race screen goes */
        s_unloadStep = 0;
        if (s_raceScreen) {
            gmpPopScreen(s_raceScreen, 0, 1, 0);
            s_raceScreen = NULL;
        }
        g_gameFlags &= ~0x30u;
        return 1;
    case 0xb:
        return unloadStep();
    case 0xc:                                   /* "Unloading..." */
        if (!g_devMode && !gmpFindAddress(GMP_FOURCC('G', 'L', 'O', 'A'), 0) && s_unloadStep > 2) {
            gmrDrawTitle(0x2a30);
            return 1;
        }
        return 1;
    case 0xe:                                   /* the unloading ended: the menus' textures again, unless another
                                                 * level loads */
        if (gmpFindAddress(GMP_FOURCC('G', 'L', 'O', 'A'), 0))
            return 1;
        sndSet3D(1);                            /* 0x495980(1) */
        r = gmrLoadInterface();
        return r ? 1 : 0;
    case 0xf:                                   /* the main menu */
        g_gameFlags |= 0x400;
        gmpPushScreen(gmrDialogProc, (void *)menuMainProc, 6);
        g_gameFlags &= ~0x400u;
        return 1;
    case 0x10:                                  /* the main menu with the screen of the mode that raced */
        g_gameFlags |= 0x400;
        menuAfterRace();
        g_gameFlags &= ~0x400u;
        return 1;
    }
    return code == 0xd || code > 0x10 ? 0 : 1;
}
