/* Game events sent by the engine (gmSendEvent 0x4a26b0, subset). Return: 1 done, 0 failed, -1 call again. */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "tex.h"
#include "rhw.h"
#include "gamefont.h"
#include "gmr.h"
#include "modfs.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "gmrapv.h"
#include "gmrvsb.h"
#include "players.h"
#include "faces.h"
#include "gminput.h"
#include "race.h"
#include "water.h"
#include "lvlobj.h"
#include "music.h"
#include "snd.h"
#include "racelogic.h"
#include "burst.h"
#include "aiemu.h"
#include "fog.h"
#include "sunflare.h"
#include "wspl.h"
#include "weather.h"
#include "devmode.h"
#include "modern.h"

/* @ 0x401000: replaces the application name buffer (0x55e044, "CREAT Studio") */
static int gmSetAppName(const char *name)
{
    if (!name)
        return 0;
    lstrcpynA(g_appName, name, sizeof(g_appName));
    return 1;
}

/* the loading screen's pictures (0x56ba98): texture, rectangle in screen fractions */
typedef struct LOADPIC {
    const char *name;
    float rect[4];
    TEXTURE *tex;
} LOADPIC;

static LOADPIC s_loadPics[] = {
    {"Desktop", {0.0f, 0.0f, 1.0f, 1.0f}, NULL},
    {"LogoRC", {0.16f, 0.04f, 0.8f, 0.8933333f}, NULL},
    {"Logo1C", {0.03125f, 0.011666667f, 0.19125f, 0.225f}, NULL},
    {"LogoCR", {0.80875f, 0.011666667f, 0.96875f, 0.225f}, NULL},
    {"LogoP3I", {0.80875f, 0.775f, 0.96875f, 0.98833334f}, NULL},
};

/* game event 0x13: the loading screen ('&STA' GMP_RENDER) once the intro is over: the desktop picture, the logos
 * over it (alpha blended) and a line of text */
static int loadingScreen(void)
{
    int i;
    if (g_introState <= 0xb || g_devMode || gmHwBusy())
        return 1;
    for (i = 0; i < (int)(sizeof(s_loadPics) / sizeof(s_loadPics[0])); i++)
        if (!s_loadPics[i].tex) {
            s_loadPics[i].tex = texCreate(s_loadPics[i].name, 3, TEXF_LOAD);
            texLoad(s_loadPics[i].tex, NULL);
        }
    for (i = 0; i < (int)(sizeof(s_loadPics) / sizeof(s_loadPics[0])); i++)
        /* (rebuild only: LogoP3I is in neither install and the original simply draws nothing there; the user
         * decided 2026-11-15 that this one picture stays empty instead of showing the missing-file stand-in) */
        if (s_loadPics[i].tex && !(i == 4 && texIsPlaceholder(s_loadPics[i].tex)))
            r2dSprite(s_loadPics[i].rect, s_loadPics[i].tex, 0xffffffffu, i < 1 ? 0 : 4, NULL);
    if (g_fontSmash26 && fontReady(g_fontSmash26)) {     /* the "loading" line, game string 0xa3c0 */
        float r[4];
        r[0] = 0.0f;
        r[1] = (float)g_screenH - 90.0f;
        r[2] = (float)g_screenW;
        r[3] = (float)g_screenH;
        fontDrawTextF(g_fontSmash26, crsConvertPtr(0xa3c0), r, FONT_PROP | FONT_HCENTER | FONT_VCENTER, 0xffffffffu);
    }
    return 1;
}

/* @ 0x4a26b0 */
int gmSendEvent(int ev)
{
    char path[MAX_PATH];
    int i;
    switch (ev) {
    case 0:
        g_appIcon = 0x65;
        return 1;
    case 1:
        return gmSetAppName("RC Cars");
    case 2:                                     /* 0x488b80("RCCars.crs") */
        _snprintf(path, sizeof(path), "%sRCCars.crs", g_sysDir);
        path[sizeof(path) - 1] = 0;
        if (!cfgLoadCrs(path))
            logWarn("Can't read %s", path);
        return 1;
    case 3:                                     /* GM_EVENT_CREATE_GMP */
        gmrVideoQuality();                      /* 0x4acec0: the switches from RenderQual / SFXQual */
        if (!gmpInit(1000, 500, 500, 0x96) || !gmpInitClasses(0x32))
            return 0;
        /* the game's pre / post procedures (0x4a4450, 0x4a4680: busy dialogs swallow input, network objects,
         * the message tracer of ^DBG) come with the interface and the network */
        return 1;
    case 6:                                     /* 0x4e31d0 not reconstructed yet */
        return 1;
    case 9:                                     /* _GM_INIT_RENDER */
        return gmInitRender();
    case 10:                                    /* _GM_INIT_HWDRIVER: the video settings into RHW (0x4a6950,
                                                 * 0x4a6be0: the rebuilt renderer has its one mode) and the sound
                                                 * driver (Sound/SndDriver; the default device so far); 2: no
                                                 * settings dialog */
        sndInit();
        modernApplyMasterVolume();              /* (modern: MasterVolume, 50 % by default) */
        return 2;
    case 0x17:                                  /* the shutdown of _GM_INIT_RENDER */
        gmTermRender();
        return 1;
    case 0xf:                                   /* _GM_INIT_AFTER_SHOW: the intro, unless -dev */
        if (!g_devMode)
            return introStep();
        return 1;
    case 0x10:                                  /* _GM_INIT_REND_USER (0x4a5f60): the game fonts and the race's
                                                 * widgets (so far the progress bar) */
        return raceWidgetsCreate();
    case 0x13:
        return loadingScreen();
    case 0xb:                                   /* _GM_INIT_SYS_ADDR_USER: the game's system addresses; so far
                                                 * 'G_IF', 'RACE', 'GSND', 'GMSI', 'A_CP' (the checkpoint markers,
                                                 * cpmark.c), 'GAIE' (aiemu.c), 'WTRL', 'FOG$' (fog.c), 'BRMN'
                                                 * and 'FOOT' (burst.c), 'SUN$' x 2 (sunflare.c, 0x4a2a99), 'WSPL'
                                                 * (wspl.c, 0x4a2a48) (the others: 'GSRV' 'GSYS' 'GLEX', '&CMD' come
                                                 * with their systems) */
        return gmrCreateGif() && raceCreateAddress() && soundCreateAddress() && gmsiCreateAddress() &&
               aiEmuCreateAddress() && cpMarkCreateAddress() && waterCreateAddress() && fogCreateAddress() &&
               burstCreateAddress() && sunCreateAddress() && wsplCreateAddress() &&
               weatherCreateAddress();   /* (not in the original: 'WTHR', the Quick race's weather, weather.c) */
    case 0x12:                                  /* _GM_INIT_LAST, once per frame from intro state 0xd */
        g_introState++;
        if (g_introState == 0xe) {              /* the interface textures; the loading screen goes */
            if (!gmrLoadInterface()) {
                /* modern (mods, 2026-11-15): with mods a missing interface texture is logged and the menus go on
                 * without it (the original stops the startup here, the loading screen stays) */
                if (!modsOn())
                    return 0;
                logErr("gmrLoadInterface(): interface textures missing (see above); the menus go on without them");
            }
            for (i = 0; i < (int)(sizeof(s_loadPics) / sizeof(s_loadPics[0])); i++)
                if (s_loadPics[i].tex) {
                    texDestroy(s_loadPics[i].tex);
                    s_loadPics[i].tex = NULL;
                }
            if (!g_devMode)                     /* the menus' music */
                musicPlay(2, 1, soundStyle());
            return -1;
        }
        if (g_introState != 0x11)
            return -1;
        /* -dev: "Initialization complete" on the console and the console focused (the console comes with
         * the interface classes of the engine); otherwise the main menu */
        if (g_devMode && (!g_dev || devNoMenu()))
            return 1;
        /* (modern developer mode: -dev shows the main menu all the same, since the original's in-game console that
         * takes its place is not rebuilt; -dev -nomenu is the original's startup, the console's `menu` opens it) */
        gmpPushScreen(gmrDialogProc, (void *)menuMainProc, 6);
        return 1;
    case 0xc:                                   /* _GM_INIT_INTERFACE_USER (0x4a3600): the widget classes (&TBL:
                                                 * the results table's parts, &VSB the tables' scroll bar);
                                                 * not here &CCK &MPR &CHA */
        return gmpRegisterClass(GMR_STT, "GMR_Static", gmrStaticProc, 99) &
               gmpRegisterClass(GMR_SLD, "GMR_Slider", gmrSliderProc, 99) &
               gmpRegisterClass(GMR_ENM, "GMR_Enum", gmrEnumProc, 99) &
               gmpRegisterClass(GMR_BTN, "GMR_Button", gmrButtonProc, 99) &
               gmpRegisterClass(GMR_MBB, "GMR_MsgBoxButton", gmrMsgButtonProc, 99) &
               gmpRegisterClass(GMR_HDR, "GMR_Header", gmrHeaderProc, 99) &
               gmpRegisterClass(GMR_SHS, "GMR_ShotList", gmrShotListProc, 99) &
               gmpRegisterClass(GMR_APV, "GMR_AnimPreview", gmrAnimPreviewProc, 99) &
               gmpRegisterClass(GMR_PGS, "GMR_Progress", gmrProgressProc, 99) &
               gmpRegisterClass(GMR_TBL, "GMR_Table", gmrTableProc, 99) &
               gmpRegisterClass(GMP_FOURCC('&', 'V', 'S', 'B'), "GMR_VSrollBar", gmrVsbProc, 99) &
               gmpRegisterClass(GMR_EDT, "GMR_Edit", gmrEditProc, 99) &
               gmpRegisterClass(GMR_HKY, "GMR_HotKey", gmrHotKeyProc, 99) & 1;
    case 0xe:                                   /* _GM_INIT_CLASSES_USER: the game object classes (0x4a37a0:
                                                 * Stone / People / Seagull / Crab here, Car with the race), the
                                                 * system faces (0x4e57d0, 0x4a2b8e), the player profiles
                                                 * (0x4e75c0, 0x4a2b9b; a new player takes a system face) */
        return lvlObjRegisterClasses() && facesLoadSys() && plrLoadAll() ? 1 : 0;
    case 0x1c:                                  /* the shutdown's first step (0x4e4780): the players' own bindings
                                                 * into RCCars.crs */
        inpSaveBindings();
        return 1;
    case 0x1a:                                  /* its shutdown */
        plrFreeAll();
        return 1;
    case 0x1b:                                  /* the shutdown of _GM_INIT_REND_USER (0x4a6190): the race's
                                                 * widgets, the top screen goes before the renderer and the
                                                 * textures (0x4a1d40 comes with the race) */
        raceWidgetsDestroy();
        return 1;
    case 0x11:                                  /* _GM_INIT_USER1 (0x4e5070(1)): the menus' mouse */
        gmsiSetMode(1);
        return 1;
    case 0x18:                                  /* the shutdown of _GM_INIT_SYS_ADDR_USER */
        gmpDestroyAddress(GMP_FOURCC('R', 'A', 'C', 'E'), 0);
        gmpDestroyAddress(GMP_FOURCC('G', 'S', 'N', 'D'), 0);
        gmpDestroyAddress(GMP_FOURCC('G', '_', 'I', 'F'), 0);
        gmpDestroyAddress(GMP_FOURCC('G', 'M', 'S', 'I'), 0);
        return 1;
    }
    return 1;
}
