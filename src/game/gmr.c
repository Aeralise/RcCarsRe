/* The game's interface resources (0x4dd530 - 0x4de310): the 'G_IF' address, which on GMP_INIT_APP scans the
 * interface databases (<DataLocation>\Interface.sb, <DataLocation>\RaceTextures.sb) for their textures, and the
 * loading / unloading of those textures around the menus (gmrLoadInterface 0x4dd750, gmrUnloadInterface
 * 0x4ddba0). The interface sounds of the same functions are made and played here too (gmrPlaySound); the car previews
 * are src\game\gmrapv.c. */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "tex.h"
#include "tio.h"
#include "mod.h"
#include "gmr.h"
#include "gmnet.h"
#include "chat.h"
#include "gmrdlg.h"
#include "gmrapv.h"
#include "gmload.h"
#include "snd.h"
#include "gamepad.h"
#include "modfs.h"
#include "placeholder.h"
#ifdef RC_NATIVE_RENDER
#include "menu3d.h"
#endif

/* how a texture of the interface table is kept (the user keys of its GLTX object) */
enum {
    GMRTEX_MENU,                    /* loaded in the menus, unloaded in a race */
    GMRTEX_PROTECTED,               /* Protected = 1: its picture stays in memory in the menus */
    GMRTEX_ALWAYS,                  /* AlwaysLoad = 1 */
    GMRTEX_RACE                     /* InRace = 1, and everything of RaceTextures.sb */
};

typedef struct GMRTEX {
    TEXTURE *tex;
    int mode;
} GMRTEX;

#define GMRTEX_MAX 0xfa
static GMRTEX s_tex[GMRTEX_MAX];    /* 0x14aa628 */
static int s_nTex;                  /* 0x14aaf08 */
static char s_ifacePath[MAX_PATH];  /* 0x14aadf8 */
static char s_racePath[MAX_PATH];   /* 0x14aaf0c */

/* @ 0x4de1a0  every GLTX of a database: a texture, kept as its keys say; param: the default mode */
static int scanTex(MODOBJ *o, int msg, void *param)
{
    const char *v;
    int mode;
    unsigned state = 0, flags = TEXF_MANUAL;
    TEXTURE *t;
    (void)msg;
    if (o->cls != MOD_GLTX)
        return modForAllChild(o, scanTex, param);
    mode = param ? *(const int *)param : GMRTEX_MENU;
    if ((v = modFindKey(o, "AlwaysLoad", NULL)) != NULL && !_stricmp(v, "1"))
        mode = GMRTEX_ALWAYS;
    if ((v = modFindKey(o, "Protected", NULL)) != NULL && !_stricmp(v, "1"))
        mode = GMRTEX_PROTECTED;
    if ((v = modFindKey(o, "InRace", NULL)) != NULL && !_stricmp(v, "1"))
        mode = GMRTEX_RACE;
    if (s_nTex >= GMRTEX_MAX) {
        logErr("gmrScanInterfaceTex(): Too many interface textures");
        return 0;
    }
    gltxTexBits(o, &state, &flags);
    t = texCreate(o->name, state, flags);
    s_tex[s_nTex].tex = t;
    s_tex[s_nTex].mode = mode;
    if (!t || !gltxSurfaceBits(o, t))
        return 0;
    if (((MODGLTX *)o)->pic)
        texSetPicture(t, ((MODGLTX *)o)->pic, 1);
    s_nTex++;
    return modForAllChild(o, scanTex, param);
}

static MODOBJ *loadDb(const char *name, char *path)
{
    char rel[MAX_PATH], loc[0x40];
    MODOBJ *db;
    if (!cfgGetStr(NULL, "DataLocation", loc, sizeof(loc)))
        return NULL;
    _snprintf(rel, sizeof(rel), "%s\\%s", loc, name);
    rel[sizeof(rel) - 1] = 0;
    if (!modFindExtFile(rel, path))
        return NULL;
    db = NULL;
    if (tioInitFile(path, 5)) {
        db = modbLoadFile(NULL, 0, NULL, NULL, NULL);
        tiohTermHandle(tioGetHandle());
    }
    if (!db)
        logErr("%s can't be load", rel);
    return db;
}

/* @ 0x4ddf50  GMP_INIT_APP of 'G_IF' */
static int gmrInitInterface(void)
{
    MODOBJ *iface, *race;
    int raceMode = GMRTEX_RACE, ok;
    iface = loadDb("Interface.sb", s_ifacePath);
    if (!iface)
        return 0;
    race = loadDb("RaceTextures.sb", s_racePath);
    if (!race) {
        modDestroy(iface);
        return 0;
    }
    ok = modForAllChild(iface, scanTex, NULL) && modForAllChild(race, scanTex, &raceMode);
    modDestroy(iface);
    modDestroy(race);
    return ok;
}

static SNDCHAN *s_gameChan;         /* 0x14aa5f8 the race's menu sounds (MenuIngameSound, with the race) */
static SNDCHAN *s_dlgChan;          /* 0x14aa5fc Interface.sb SNCH 'Dialog sounds' */
static SNDCHAN *s_ctlChan[3];       /* 0x14ab010 'Control sounds', three times */
static int s_ctlId[3];              /* 0x14aa618 the control each one plays for */

/* @ 0x4ddcf0  an interface sound: 0 button focus, 1 arrow focus, 2 arrow press, 3 button press, 4 race button
 * focus, 5 race button press, 6 message box question, 7 message box error (on a control channel, the one already
 * playing for that control, else a free one, else the one playing the lowest sound up to this one), 8 / 9 the
 * screen changes (the dialog channel; the controls stop), -1 the controls stop */
void gmrPlaySound(int n, int ctlId)
{
    int i, best = -1;
    padMenuSound(n);                /* (modern HapticsMenu: what the menu did, felt in the pad) */
    if (s_gameChan) {
        if (n >= 0 && n <= 3)
            sndChannelPlay(s_gameChan, n);
        else if (n == 7)
            sndChannelPlay(s_gameChan, 4);
        else
            logErr("try to play unexpected sound in game");
        return;
    }
    if (n > 7) {
        logLevel(6, "play: CHANGE_SCREEN\n");
        if (s_dlgChan)
            sndChannelPlay(s_dlgChan, n - 8);
        for (i = 0; i < 3; i++)
            if (s_ctlChan[i])
                sndChannelPlay(s_ctlChan[i], -1);
        return;
    }
    if (n == -1) {
        logLevel(6, "play: STOP_ALL_CHANNELS\n");
        for (i = 0; i < 3; i++)
            if (s_ctlChan[i])
                sndChannelPlay(s_ctlChan[i], -1);
        return;
    }
    logLevel(6, "play: nmb %d ctlID %d\n", n, ctlId);
    for (i = 0; i < 3; i++)
        if (s_ctlChan[i] && sndChannelPlaying(s_ctlChan[i]) && s_ctlId[i] == ctlId) {
            sndChannelPlay(s_ctlChan[i], n);
            return;
        }
    for (i = 0; i < 3; i++)
        if (s_ctlChan[i] && !sndChannelPlaying(s_ctlChan[i])) {
            sndChannelPlay(s_ctlChan[i], n);
            s_ctlId[i] = ctlId;
            return;
        }
    for (i = 0; i < 3; i++)                     /* (on a tie the original takes the one started later) */
        if (s_ctlChan[i] && sndChannelCurrent(s_ctlChan[i]) <= n &&
            (best < 0 || sndChannelCurrent(s_ctlChan[i]) < sndChannelCurrent(s_ctlChan[best])))
            best = i;
    if (best >= 0) {
        sndChannelPlay(s_ctlChan[best], n);
        s_ctlId[best] = ctlId;
    }
}

/* the dialog and control sounds' channels (from the interface database, read again) */
static void loadSounds(void)
{
    MODOBJ *db = NULL, *dlg, *ctl;
    int i;
    if (tioInitFile(s_ifacePath, 5)) {
        db = modbLoadFile(NULL, 0, NULL, NULL, NULL);
        tiohTermHandle(tioGetHandle());
    }
    dlg = db ? modFindName(db, "Dialog sounds", MOD_SNCH, 0) : NULL;
    ctl = db ? modFindName(db, "Control sounds", MOD_SNCH, 0) : NULL;
    if (!s_dlgChan && dlg)
        s_dlgChan = sndChannelCreate(dlg);
    for (i = 0; i < 3; i++)
        if (!s_ctlChan[i] && ctl)
            s_ctlChan[i] = sndChannelCreate(ctl);
    /* 0x496000: the sounds of the channels loaded (the interim channels load theirs when made) */
    if (db)
        modDestroy(db);
}

/* the part of 0x4dd750 for a Protected texture: the file's picture kept in the texture. Modern (mods): a mod's file
 * that fails is left out by modfs and the game's own is read (the search runs again) */
static int protectedLoad(TEXTURE *t)
{
    const char *path = texFindFile(t->name, NULL);
    csiPICTURE *pic = path ? csiLoadPicture(path) : NULL;
    int ph = 0;
    if (!pic && path && modsOn() && (path = texFindFile(t->name, NULL)) != NULL)
        pic = csiLoadPicture(path);
    if (!path && phOn() && (pic = phTexturePicture(512, 512)) != NULL) {
        /* rebuild only (src\modern\placeholder.c): the file is found nowhere, the placeholder is kept instead */
        logMsg("gmrLoadInterface(): texture %s not found, placeholder used", t->name);
        ph = 1;
    }
    if (!pic)
        return 0;
    texSetPicture(t, pic, 1);
    csiDestroyImage(pic);
    if (ph)
        texMarkPlaceholder(t);
    return 1;
}

/* rebuild only (the mods' live reload, src\modern\modreload.c): t is one of the interface's Protected textures */
int gmrIsProtectedTex(const TEXTURE *t)
{
    int i;
    for (i = 0; t && i < s_nTex; i++)
        if (s_tex[i].tex == t)
            return s_tex[i].mode == GMRTEX_PROTECTED;
    return 0;
}

/* rebuild only (the live reload): a Protected texture's picture read again (on the hardware again when it was) */
int gmrReloadProtectedTex(TEXTURE *t)
{
    int up = (t->state & TEXS_UPLOADED) != 0, ok = protectedLoad(t);
    if (ok && up) {
        unsigned keep = t->flags & TEXF_MANUAL;
        t->flags &= ~TEXF_MANUAL;
        texLoad(t, gmTexCheck);
        t->flags |= keep;
    }
    return ok;
}

/* @ 0x4dd750 (the textures)  before the menus: the menu textures on the hardware, the race ones off */
int gmrLoadInterface(void)
{
    int i, ok = 1;
    for (i = 0; i < s_nTex; i++) {
        TEXTURE *t = s_tex[i].tex;
        if (!t || !t->name[0])
            continue;
        if (s_tex[i].mode == GMRTEX_PROTECTED) {
            protectedLoad(t);
        } else if (s_tex[i].mode == GMRTEX_RACE) {
            texUnload(t);
            t->flags |= TEXF_MANUAL;
        } else {
            t->flags &= ~TEXF_MANUAL;
            if (!texLoad(t, gmTexCheck)) {
                logErr("gmrLoadInterface(): Texture file %s not found", t->name);
                ok = 0;
            }
        }
    }
    /* the dialog / control sounds, the car previews: Car1..3 models, CarPreview1..3 cameras */
    loadSounds();
    menuCarsLoad();
#ifdef RC_NATIVE_RENDER
    menu3dResume();                 /* (native renderer: a mod's 3D menu scene may load again, src\modern\menu3d.c) */
#endif
    logLevel(0, "gmrLoadInterface(): complete\n");
    return ok;
}

#ifdef RC_NATIVE_RENDER
/* native renderer (rebuild only): the race's textures (mode InRace: RaceTextures.sb and the like - the sea's foam and its
 * coast mask among them) loaded for the 3D menu's level as gmrUnloadInterface loads them for a race (on), and let
 * go again as gmrLoadInterface does (off); the menus' own textures stay */
int gmrRaceTextures(int on)
{
    int i, ok = 1;
    for (i = 0; i < s_nTex; i++) {
        TEXTURE *t = s_tex[i].tex;
        if (!t || !t->name[0] || s_tex[i].mode != GMRTEX_RACE)
            continue;
        if (on) {
            t->flags &= ~TEXF_MANUAL;
            if (!texLoad(t, gmTexCheck))
                ok = 0;
        } else {
            texUnload(t);
            t->flags |= TEXF_MANUAL;
        }
    }
    return ok;
}

#endif
/* @ 0x4ddba0  before a race: the reverse, and the car previews go */
int gmrUnloadInterface(void)
{
    int i, ok = 1;
    for (i = 0; i < s_nTex; i++) {
        TEXTURE *t = s_tex[i].tex;
        if (!t || !t->name[0])
            continue;
        switch (s_tex[i].mode) {
        case GMRTEX_PROTECTED:
            texSetPicture(t, NULL, 0);
            texUnload(t);
            t->flags |= TEXF_MANUAL;
            break;
        case GMRTEX_ALWAYS:
            break;
        case GMRTEX_RACE:
            t->flags &= ~TEXF_MANUAL;
            if (!texLoad(t, gmTexCheck))
                ok = 0;
            break;
        default:
            texUnload(t);
            t->flags |= TEXF_MANUAL;
            break;
        }
    }
    /* the dialog / control sounds (0x496080: the sounds' memory, with the sound table), the car previews'
     * instances and cameras */
    sndChannelDestroy(s_dlgChan);
    s_dlgChan = NULL;
    for (i = 0; i < 3; i++) {
        sndChannelDestroy(s_ctlChan[i]);
        s_ctlChan[i] = NULL;
    }
    menuCarsUnload();
#ifdef RC_NATIVE_RENDER
    menu3dUnload();                 /* (native renderer: the mod's 3D menu scene goes before the race) */
#endif
    return ok;
}

/* @ 0x4dd530  'G_IF': the interface textures, the menu's light beams moving (GMP_TIMER); its creation and
 * destruction register / unregister the network's chat lines (net id 6 -> 0x3ef, 0x491d60 / 0x491e00), which go
 * into the chat store (0x3ef -> 0x4adcf0) */
static int gifProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    (void)from;
    (void)user;
    switch (msg) {
    case GMP_CREATE:
        gmNetRegister(6, 0x3ef, self);
        return 1;
    case GMP_DESTROY:
        gmNetUnregister(self);
        return 1;
    case 0x3ef:
        if (param && ((const GMNETMSG *)param)->data) {
            chatStoreNet(((const GMNETMSG *)param)->data, ((const GMNETMSG *)param)->size,
                         ((const GMNETMSG *)param)->sender);
            if (((const GMNETMSG *)param)->size >= 0x3c) {     /* (modern: the host's chat log) */
                char t[0x3d];
                memcpy(t, ((const GMNETMSG *)param)->data, 0x3c);
                t[0x3c] = 0;
                netChatLogLine(((const GMNETMSG *)param)->sender, t);
            }
        }
        return 1;
    case GMP_TIMER:
        gmrBeamsMove(g_gmp.dt);
        return 1;
    case GMP_INIT_APP:
        return gmrInitInterface();
    case GMP_INIT_MAP: {            /* 0x4de140: with a map the interface sounds 0 .. 3 and 7 go to the channel
                                     * `MenuIngameSound` of the database (2D, plays in pause; gmrPlaySound) */
        MODOBJ *snch = modFindName(modGetDBRoot(), "MenuIngameSound", MOD_SNCH, 0);
        if (!s_gameChan && snch) {
            s_gameChan = sndChannelCreate(snch);
            logLevel(5, "SND: MenuIngameSound channel %s (%i sounds)\n", s_gameChan ? "made" : "not made",
                     sndChannelCount(s_gameChan));
        }
        return 1;
    }
    case GMP_TERM_MAP:              /* 0x4dd670: six dialog variables cleared (0x14aa60c .. 0x14ab024, not rebuilt),
                                     * 0x4de180 */
        if (s_gameChan) {
            sndChannelDestroy(s_gameChan);
            s_gameChan = NULL;
        }
        return 1;
    case GMP_TERM_APP:              /* 0x4de130 */
        gmrUnloadInterface();
        menuCarsUnload();
#ifdef RC_NATIVE_RENDER
        menu3dUnload();
#endif
        s_nTex = 0;
        return 1;
    }
    return 1;
}

int gmrCreateGif(void)
{
    return gmpCreateAddress(GMP_FOURCC('G', '_', 'I', 'F'), 0, GMPA_CLASS_TICK, gifProc, NULL, 0x51) != NULL;
}
