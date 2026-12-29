/* Program entry (WinMain 0x48b5b0, gmMain 0x48b600), the system addresses '&DLL' (0x4896a0) and '&STA'
 * (0x489a90), and the startup sequencer (0x48a2a0).
 * The sequencer is driven by the '&STA' gmp address: every frame's GMP_TIMER broadcast runs one step (0..110);
 * a step that gets -1 from the game waits for the next frame. After _GM_INIT_LAST the address destroys itself; if a
 * step fails it is destroyed early, and its GMP_DESTROY reports the failure and quits.
 * Reconstructed steps: _GM_INIT_SHOW_SPLASH, _GM_INIT_SHOW_WND, _GM_INIT_AFTER_SHOW (intro), _GM_INIT_REND_USER,
 * _GM_INIT_USER1, _GM_INIT_INIT_APP, _GM_INIT_SLIDER_CHANGE and _GM_INIT_LAST. The loading steps in between
 * (models, scripts, database, sound, renderer, system addresses, interface classes) are not reconstructed yet and
 * only advance the counter, like the unused step numbers do in the original. */
#include <stdarg.h>
#ifdef _WIN32
#include <objbase.h>
#endif
#include <stdlib.h>
#include <string.h>
#include "net.h"
#include "gmnet.h"
#include "gm.h"
#include "gmp.h"
#include "tio.h"
#include "mod.h"
#include "r3dobj.h"
#include "r3dscene.h"
#ifdef RC_NATIVE_RENDER
#include "../native/njobs.h"
#include "../native/nperf.h"
#endif
#include "crsdll.h"
#include "modern.h"
#include "gmview.h"
#include "tex.h"
#include "rhw.h"
#include "splfile.h"
#include "gminput.h"
#include "music.h"
#include "snd.h"
#include "modfs.h"
#include "discord.h"
#include "devmode.h"
#include "luamod.h"
#include "gamepad.h"
#include "plat.h"
#include "gmrovl.h"

HINSTANCE g_hInstance;              /* 0x57dd48 */
HWND g_splashWnd;                   /* 0x148fc44 */
int g_devMode;                      /* 0x147d544 */
unsigned g_gameFlags;               /* 0x149a710 */
char g_sysDir[MAX_PATH];            /* 0x584e4c */
char g_appName[64] = "CREAT Studio";/* 0x55e044 */

#define STEP_LAST 0x6e
static int s_step;                  /* 0x148fc4c */
static GMPADDR *s_dllCmd;           /* 0x148fa34 '&CMD' address of CRSGame20.dll */

/* names of the steps (copied into a local buffer by each step of 0x48a2a0); NULL: an unused number */
static const char *const s_stepNames[STEP_LAST + 1] = {
    [0] = "_GM_INIT_FIRST", [2] = "_GM_INIT_SHOW_SPLASH", [4] = "_GM_INIT_DEBUG", [5] = "_GM_INIT_DEBUG_RND",
    [6] = "_GM_INIT_DUMMY3 = ps2DMA_MemInit", [7] = "_GM_INIT_MODELS", [8] = "_GM_INIT_MODELS_EXT",
    [10] = "_GM_INIT_GMCAMERA", [11] = "_GM_INIT_GMSCENE", [13] = "_GM_INIT_NOISE_INIT",
    [14] = "_GM_INIT_VISION_INIT", [15] = "_GM_INIT_CDT_INIT", [17] = "_GM_INIT_SCRIPT_INIT",
    [18] = "_GM_INIT_SCRIPT_USER", [20] = "_GM_INIT_CONFIG_GM", [21] = "_GM_INIT_DEBUG_LEVEL",
    [22] = "_GM_INIT_SLIDERS", [23] = "_GM_INIT_SPLINES", [24] = "_GM_INIT_SCRIPTS", [25] = "_GM_INIT_SOUNDMNG",
    [27] = "_GM_INIT_RENDER", [29] = "_GM_INIT_RHW", [31] = "_GM_INIT_DATABASE", [32] = "_GM_INIT_LOAD_SCRP",
    [33] = "_GM_INIT_LOAD_MOD", [35] = "_GM_INIT_LOAD_SND_CHAN", [36] = "_GM_INIT_LOAD_SOUNDS",
    [38] = "_GM_INIT_HWDRIVER", [39] = "_GM_INIT_SYS_ADDR_SNDCD", [41] = "_GM_INIT_SYS_ADDR_SNDMP",
    [43] = "_GM_INIT_SYS_ADDR_INPUT", [45] = "_GM_INIT_SYS_ADDR_INPUTR", [47] = "_GM_INIT_SYS_ADDR_RENDER",
    [49] = "_GM_INIT_SYS_ADDR_ANIMTEX", [51] = "_GM_INIT_SYS_ADDR_VOLMNG", [53] = "_GM_INIT_SYS_ADDR_ZERO",
    [55] = "_GM_INIT_SYS_ADDR_VISVOL", [56] = "_GM_INIT_SYS_ADDR_NETWORK", [59] = "_GM_INIT_SYS_ADDR_USER",
    [63] = "_GM_INIT_DBTEX", [65] = "_GM_INIT_INTERFACE_DSK", [66] = "_GM_INIT_INTERFACE_MSG",
    [67] = "_GM_INIT_INTERFACE_CON", [68] = "_GM_INIT_INTERFACE_SCN", [72] = "_GM_INIT_INTERFACE_USER",
    [76] = "_GM_INIT_CLASSES_DUMMY", [77] = "_GM_INIT_CLASSES_DYNAMIC", [81] = "_GM_INIT_CLASSES_USER",
    [83] = "_GM_INIT_CHECKINSTALL", [85] = "_GM_INIT_SHOW_WND", [86] = "_GM_INIT_AFTER_SHOW",
    [88] = "_GM_INIT_HARDWARE", [89] = "_GM_INIT_HW_WAIT", [91] = "_GM_INIT_TEX_PRELOAD",
    [92] = "_GM_INIT_REND_SYS", [93] = "_GM_INIT_REND_USER", [95] = "_GM_INIT_USER1", [97] = "_GM_INIT_TEX_ALL",
    [99] = "_GM_INIT_SOUND_AL", [101] = "_GM_INIT_INIT_APP", [102] = "_GM_INIT_SLIDER_CHANGE",
    [103] = "_GM_INIT_CHECK_INI", [105] = "_GM_INIT_AUTOEXEC_GM", [107] = "_GM_INIT_DEBUG_GM",
    [109] = "_GM_INIT_DEBUGMAP", [110] = "_GM_INIT_LAST"};

/* the startup dialog hidden and destroyed (ShowWindow SW_HIDE + DestroyWindow; Linux has none) */
static void splashClose(void)
{
#ifdef _WIN32
    ShowWindow(g_splashWnd, SW_HIDE);
    DestroyWindow(g_splashWnd);
#endif
}

/* _GM_INIT_SHOW_SPLASH: the "Please wait..." startup dialog (CRSShowStartup), titles from game string 1 and 3 */
static int stepShowSplash(void)
{
    int r = gmSendEvent(6), ctrl = 0;
    char text[0x80];
    if (r == -1)
        return -1;
    if (r == 2)
        return 1;
    /* (modern, 2026-11-20: no "Please wait" box at all - the original's dialog 102 of CRSGame20.dll is no longer in
     * the exe (StartupDialog=0 had been the default since 2026-11-16); the game window still gets its title, and
     * g_splashWnd stays NULL, so the steps that would close the box do nothing) */
    (void)ctrl;
    if (crsGetString(NULL, 1, text, sizeof(text)) > 0)
        platSetTitle(text);
    return r != 0;
}

/* a step that is a game event: -1 waits, 0 fails */
static int stepEvent(int ev)
{
    return gmSendEvent(ev);
}

/* @ 0x48a2a0  one step per GMP_TIMER of the '&STA' address */
static void gmInitStep(GMPADDR *self)
{
    const char *name;
    int r = 1, ev;
    unsigned size[2];
    ev = gmSendEvent(5);
    if (ev == -1)
        return;
    if (ev == 0) {
        gmpDestroyAddress(GMP_ID_STA, 0);
        return;
    }
    name = s_step <= STEP_LAST ? s_stepNames[s_step] : "UNKNOWN";
    switch (s_step) {
    case 2:
        r = stepShowSplash();
        break;
    case 7:                                     /* _GM_INIT_MODELS: the database kinds; the mesh conversion's
                                                 * flags and the game's hook */
        r = modInit();
        g_mod2Flags = 0xa12121;
        g_mod2Hook = gmObjConverted;
        break;
    case 11:                                    /* _GM_INIT_GMSCENE */
        g_scene = sceneCreate();
        r = g_scene != NULL;
        break;
    case 23:                                    /* _GM_INIT_SPLINES */
        r = splInitTable();
        break;
    case 27:                                    /* _GM_INIT_RENDER: renderer and texture manager */
        r = stepEvent(9);
        if (r != 1) {
            gmpDestroyAddress(GMP_ID_STA, 0);
            return;
        }
        break;
    case 29:                                    /* _GM_INIT_RHW */
        r = rhwInit();
        break;
    case 31:                                    /* _GM_INIT_DATABASE */
        r = gmInitDatabase();
        break;
    case 33:                                    /* _GM_INIT_LOAD_MOD: the startup models' prototypes */
        r = gmLoadModels();
        break;
    case 38:                                    /* _GM_INIT_HWDRIVER: the sound driver (game event 10, 2 = no
                                                 * settings dialog), then the video driver */
        r = stepEvent(10);
        if (r != -1 && r != 0)
            r = gmHwDriver(r == 1);
        break;
    case 41:                                    /* _GM_INIT_SYS_ADDR_SNDMP: the music ('GSMP') */
        r = musicCreateAddress();
        break;
    case 43:                                    /* _GM_INIT_SYS_ADDR_INPUT */
        r = inpCreateAddress();
        break;
    case 47:                                    /* _GM_INIT_SYS_ADDR_RENDER */
        r = gmCreateGrnd();
        break;
    case 56:                                    /* _GM_INIT_SYS_ADDR_NETWORK: 'GNET' (0x491c40, on with NET_Init)
                                                 * and 'GSRV' (src\net\gmnet.c) */
        r = gmNetCreateAddress();
        break;
    case 59:                                    /* _GM_INIT_SYS_ADDR_USER: game event 0xb */
        r = stepEvent(0xb);
        break;
    case 81:                                    /* _GM_INIT_CLASSES_USER: game event 0xe */
        r = stepEvent(0xe);
        break;
    case 65:                                    /* _GM_INIT_INTERFACE_DSK (0x48acf0) */
        r = gmpRegisterClass(GMP_FOURCC('&', 'D', 'S', 'K'), "GMR_Desktop", gmrDesktopProc, 0xe);
        break;
    case 66:                                    /* _GM_INIT_INTERFACE_MSG (0x48ad2f) */
        r = gmpRegisterClass(GMP_FOURCC('&', 'M', 'S', 'G'), "GMR_Messages", gmrMessagesProc, 0x63);
        break;
    case 68:                                    /* _GM_INIT_INTERFACE_SCN */
        r = gmpRegisterClass(GMP_FOURCC('&', 'S', 'C', 'N'), "GMR_StatScene", gmrStatSceneProc, 0x62);
        break;
    case 72:                                    /* _GM_INIT_INTERFACE_USER: game event 0xc */
        r = stepEvent(0xc);
        break;
    case 63:                                    /* _GM_INIT_DBTEX */
        r = gmInitDbTextures();
        break;
    case 85:                                    /* _GM_INIT_SHOW_WND */
        platShowWindow(1);                      /* ShowWindow(SW_SHOW), UpdateWindow (plat_win32.c) */
        if (modernBorderless())                 /* modern: active, so Windows hides the taskbar over it */
            platWindowToFront();
        if (g_splashWnd) {
            splashClose();
            g_splashWnd = NULL;
        }
        break;
    case 86:                                    /* _GM_INIT_AFTER_SHOW: the intro */
        r = stepEvent(0xf);
        break;
    case 88:                                    /* _GM_INIT_HARDWARE: mode, then 'GRND' loads */
        r = gmHardware(0);
        break;
    case 89:                                    /* _GM_INIT_HW_WAIT */
        if (gmHwBusy())
            return;
        break;
    case 91:                                    /* _GM_INIT_TEX_PRELOAD */
        r = texLoadAll(NULL, TEXF_PRELOAD) <= 0;
        break;
    case 92:                                    /* _GM_INIT_REND_SYS */
        r = gmRendSys();
        break;
    case 97:                                    /* _GM_INIT_TEX_ALL */
        r = texLoadAll(NULL, 0) <= 0;
        break;
    case 93:                                    /* _GM_INIT_REND_USER */
        r = stepEvent(0x10);
        break;
    case 95:                                    /* _GM_INIT_USER1: only 1 is success */
        r = stepEvent(0x11);
        if (r != -1)
            r = r == 1;
        break;
    case 105:                                   /* _GM_INIT_AUTOEXEC_GM ("Loading autoexec.gm" on the console,
                                                 * which comes with the interface); its result does not count */
        logLevel(5, "Loading autoexec.gm\n");
        gmRunScript("autoexec.gm");
        break;
    case 107:                                   /* _GM_INIT_DEBUG_GM: -dev only */
        if (g_devMode) {
            logLevel(5, "Loading debug.gm\n");
            gmRunScript("debug.gm");
        }
        break;
    case 101:                                   /* _GM_INIT_INIT_APP; 0x84 tells the DLL the screen size */
        size[0] = (unsigned)g_screenW;          /* 0x564840 */
        size[1] = (unsigned)g_screenH;
        r = gmpBroadcast(GMP_INIT_APP, NULL, GMPB_CLASSES | GMPB_STOP, self, NULL, NULL);
        gmpBroadcastMsg(0x84, size, 0);
        break;
    case 102:                                   /* _GM_INIT_SLIDER_CHANGE */
        gmpBroadcastMsg(0x85, NULL, GMPB_CLASSES);
        break;
    case STEP_LAST:
        if (gmSendEvent(0x12) == -1)
            return;
        if (!g_logLevel || !g_cfgDebugLevel)  /* the log stays open with a DebugLevel line in Config.gm */
            logLevel(0, NULL);
        logLevel(5, "%s: done, startup complete\n", name);
        gmpDestroyAddress(GMP_ID_STA, 0);
        return;
    default:
        if (s_step > STEP_LAST)
            r = 0;
        else if (name)
            logLevel(8, "%s: not reconstructed yet, skipped\n", name);
        break;
    }
    if (r == -1)
        return;
    if (r == 0) {
        logErr("%s failed", name);
        gmpDestroyAddress(GMP_ID_STA, 0);
        return;
    }
    if (name && s_stepNames[s_step])
        logLevel(5, "%s: done\n", name);
    s_step++;
}

/* @ 0x48a230  a startup step failed: the DLL's failure dialog (CRSFailInitEx / CRSFailInit with the step's
 * message or code, 0x489f70; not rebuilt yet), then quit */
void gmFailInit(int step, int code, int quit)
{
    logErr("Initialization failed at step %i (%s), code %i", step,
           step <= STEP_LAST && s_stepNames[step] ? s_stepNames[step] : "UNKNOWN", code);
    if (quit)
        gmQuit();
}

/* @ 0x489a90  '&STA': the startup sequencer address; gmp is idle while it lives */
static int staProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    (void)from;
    (void)param;
    (void)user;
    switch (msg) {
    case GMP_CREATE:
        s_step = 0;
        gmpSetGMPIdle();
        return 1;
    case GMP_DESTROY:
        gmpClearGMPIdle();
        if (g_splashWnd) {
            splashClose();
            g_splashWnd = NULL;
        }
        if (s_step != STEP_LAST) {
            if (s_step > 0x58)
                gmStopHardware();
            if (s_step > 0)
                gmFailInit(s_step, 0, 1);
        }
        return 1;
    case GMP_TIMER:
        gmInitStep(self);
        return 1;
    case GMP_RENDER:                            /* the loading screen */
        gmSendEvent(0x13);
        return 1;
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:
        return 1;
    }
    return 0;
}

/* @ 0x4896a0  '&DLL': CRSGame20.dll; its GMP_CREATE starts the DLL (rebuilt in src\crsdll) and gives the DLL's
 * command handler a '&CMD' address */
static int dllProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0;
    GMPPROC cmd;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
        cmd = crsGameInitDll(g_devMode);
        if (!cmd) {
            logErr("CRSGameInitDll entry 0x%08X not found or not inited", 0);
            return 0;
        }
        logMsg("gmpCreateAddress(): COMMAND #DLL");
        s_dllCmd = gmpCreateAddress(GMP_ID_CMD, gmpGetFreeNmb(GMP_ID_CMD), GMPA_CLASS_TICK, cmd, NULL, 10);
        if (!s_dllCmd) {
            logErr("gmpCreateAddress(): COMMAND #DLL failed");
            return 0;
        }
        return 1;
    case GMP_DESTROY:
        if (s_dllCmd)
            gmpDestroyAddressPtr(s_dllCmd);
        return 1;
    case GMP_INIT_APP:          /* CRSGameSetPath: the DLL's Settings folder (not needed by the rebuilt parts) */
    case GMP_TIMER:
    case GMP_SYSTEM_STOP:
    case GMP_SYSTEM_RESUME:
    case GMP_TIMER_CLASS:
    case 0x68:
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    }
    return 0;
}

/* @ 0x489bd0  _gmExecuteTimerShutdown: unwinds the startup steps, last first (the steps rebuilt so far) */
static void gmShutdown(void)
{
#ifdef RC_NATIVE_RENDER
    char step[24];
#endif
    gmSendEvent(0x1c);
    logLevel(0, "_gmExecuteTimerShutdown: %i\n", s_step);
    while (--s_step > 0) {
        switch (s_step) {
        case 2:
            if (g_splashWnd) {
                splashClose();
                g_splashWnd = NULL;
            }
            break;
        case 0x17:
            splTermTable();
            break;
        case 0xb:
            sceneDestroy(g_scene);
            g_scene = NULL;
            break;
        case 7:
            modTerm();
            break;
        case 0x1b:
            gmSendEvent(0x17);
            break;
        case 0x1d:
            if (rhwIsActive())
                rhwTermHW();
            rhwTerm();
            break;
        case 0x1f:
            gmTermDatabase();
            break;
        case 0x26:                              /* the sound driver */
            sndTerm();
            break;
        case 0x29:
            gmpDestroyAddress(GMP_FOURCC('G', 'S', 'M', 'P'), 0);
            break;
        case 0x2b:
            gmpDestroyAddress(GMP_FOURCC('G', 'I', 'N', 'P'), 0);
            break;
        case 0x2f:
            gmpDestroyAddress(GMP_FOURCC('G', 'R', 'N', 'D'), 0);
            break;
        case 0x3b:
            gmSendEvent(0x18);
            break;
        case 0x51:
            gmSendEvent(0x1a);
            break;
        case 0x5d:
            gmSendEvent(0x1b);
            break;
        case 0x55:
            platShowWindow(0);
            break;
        case 0x58:
            gmStopHardware();
            break;
        case 0x5c:
            gmTermRendSys();
            break;
        }
#ifdef RC_NATIVE_RENDER
        _snprintf(step, sizeof(step), "shutdown step 0x%x", s_step);     /* (RCCARSRE_FRAMELOG) */
        nperfExit(step);
#endif
    }
    s_step = 0;
}

/* base directory: the exe's folder, or the current directory when the game data (Config.gm) is there */
static void findSysDir(void)
{
    char path[MAX_PATH], *slash;
    platExePath(path, MAX_PATH);
    slash = strrchr(path, '\\');
    if (slash)
        slash[1] = 0;
    lstrcpynA(g_sysDir, path, MAX_PATH - 16);
    lstrcatA(path, "Config.gm");
    if (platFileAttr(path) == PLAT_ATTR_NONE) {
        platGetCwd(g_sysDir, MAX_PATH - 16);    /* GetCurrentDirectoryA */
        if (g_sysDir[0] && g_sysDir[lstrlenA(g_sysDir) - 1] != '\\')
            lstrcatA(g_sysDir, "\\");
    }
}

/* the switches of 0x488320 that matter before the renderer exists */
static void parseCmdLine(const char *cmd)
{
    const char *s;
    if (!cmd || !*cmd) {
        logMsg("No command line arguments");
        return;
    }
    logMsg("Argument: %s", cmd);
    if (strstr(cmd, "-dev")) {
        logMsg("-dev mode on");
        g_devMode = 1;
    }
    if (strstr(cmd, "-mute")) {         /* modern (not in the original): silent - for test runs beside other work */
        logMsg("-mute: no sound (effects, music, the videos' sound)");
        g_modern.mute = 1;
    }
    if (strstr(cmd, "-novid")) {        /* modern (not in the original): the intro videos are skipped */
        logMsg("-novid: no intro videos");
        g_modern.noVideo = 1;
    }
    {   /* modern (not in the original): -vr turns VR on as [VR] Vr=1 does (src\modern\vr.c) */
        const char *v = cmd;
        while ((v = strstr(v, "-vr")) != NULL) {
            if ((v == cmd || v[-1] == ' ' || v[-1] == '\t') && (!v[3] || v[3] == ' ' || v[3] == '\t')) {
                logMsg("-vr: VR through OpenXR");
                g_modern.vr = 1;
                break;
            }
            v += 3;
        }
    }
    s = strstr(cmd, "-debug ");
    if (s) {
        g_logLevel = atoi(s + 7);
        logMsg("-debug mode level %i", g_logLevel);
    }
    devParseCmdLine(cmd);           /* modern: the developer mode's switches (src\modern\devmode.c) */
}

/* @ 0x489070  tio warnings to the log (level 5; the original also echoes them on the console) */
static void __cdecl tioWarningCB(const char *fmt, ...)
{
    char buf[0x400];
    va_list ap;
    if (!fmt || g_logLevel < 5)
        return;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    logLevel(5, "%s\n", buf);
}

/* @ 0x4890d0  tio errors to the log (level 2; the original also hands them to the DLL's CRSGmdErrorCB) */
static void __cdecl tioErrorCB(const char *fmt, ...)
{
    char buf[0x400];
    va_list ap;
    if (!fmt || g_logLevel < 2)
        return;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    logLevel(2, "%s\n", buf);
}

/* @ 0x48b600 (startup order of the parts that exist) */
static int gmMain(const char *cmdLine)
{
    char path[MAX_PATH];
    int r;
    {   /* modern (Discord's launch for a join, discord.c): -gamedir "<folder>" makes that folder the current one */
        const char *g = cmdLine ? strstr(cmdLine, "-gamedir ") : NULL;
        if (g) {
            char dir[MAX_PATH];
            int n = 0;
            g += 9;
            while (*g == ' ')
                g++;
            if (*g == '"') {
                for (g++; *g && *g != '"' && n < MAX_PATH - 1; g++)
                    dir[n++] = *g;
            } else
                for (; *g && *g != ' ' && n < MAX_PATH - 1; g++)
                    dir[n++] = *g;
            dir[n] = 0;
            if (n)
                platSetCwd(dir);            /* SetCurrentDirectoryA */
        }
    }
    findSysDir();
    netInstanceInit(cmdLine);       /* modern: -instance N picks the log's name (src\net\netinst.c) */
    logOpen();
    logMsg("CREAT Demolisher started");
#ifdef _WIN32
    logMsg("Build date: %s %s (rebuild)", __DATE__, __TIME__);
#else
    {   /* (Linux) the link's time from out\linux\gen\builddate.c, written by tools\build_linux.py at every build:
         * __DATE__ / __TIME__ here came from zig's compile cache, i.e. the last time gminit.c itself changed */
        extern const char g_rcreBuildDate[];
        logMsg("Build date: %s (rebuild, Linux)", g_rcreBuildDate);
    }
    platWatchStart();               /* (Linux diagnostics) the stall watchdog, src\plat\crash_posix.c */
#endif
    modernLoad();
    netCfgLoad();                   /* modern: [Modern] Net*, an instance's overlay */
    parseCmdLine(cmdLine);
    devInit();                      /* modern: -dev's console window and Saves\Dev (nothing without -dev) */
    modsInit();                     /* modern: the mods folder (src\modern\modfs.c), before any game file is read */
    if (!netInstanceSkipCheck() && !gmCheckInstance())     /* (modern: not for -instance N) */
        return 0;
    crsInitApp(NULL, NULL, 0x108);
    logMsg("Default configuration path: %s", g_sysDir);
    gmSendEvent(0);
    gmSendEvent(1);
    gmSendEvent(2);
    if (!tioInit())
        return 0;
    tioSetWarningCB(tioWarningCB);
    tioSetErrorCB(tioErrorCB);
    _snprintf(path, sizeof(path), "%sconfig.gm", g_sysDir);
    path[sizeof(path) - 1] = 0;
    if (!cfgLoadGm(path))
        logWarn("Error loading %s", path);
    devAfterConfig();               /* modern: -dev -logs keeps the full log level over Config.gm's DebugLevel */
    modsReport();                   /* modern: what the mods replace (the packs are known now) */
    if (g_logLevel == 0)
        logLevel(0, NULL);
#ifdef _WIN32
    CoInitialize(NULL);             /* interim for the COM helper class at 0x405560 */
#endif
    if (!gmCreateWnd())
        return 0;
    logMsg("Main window 0x%08X", (unsigned)(UINT_PTR)g_hWnd);
    logMsg("Call GM_EVENT_CREATE_GMP");
    r = gmSendEvent(3);
    logMsg("GM_EVENT_CREATE_GMP return code: %i", r);
    if (r != 1) {
        logErr("gmpInit(): Not enough memory");
        return -1;
    }
    logMsg("gmpCreateAddress(): SystemDll #0");
    if (!gmpCreateAddress(GMP_ID_DLL, 0, GMPA_CLASS_TICK, dllProc, NULL, 1)) {
        logMsg("gmpCreateAddress(): SystemDll #0 failed");
        return -1;
    }
    crsLoadLanguage();
    discordInit();                  /* modern: Discord Rich Presence's worker (src\modern\discord.c), after the language */
    logMsg("gmpCreateAddress(): Startup #0");
    if (!gmpCreateAddress(GMP_ID_STA, 0, GMPA_CLASS_TICK | GMPA_VISIBLE, staProc, NULL, 1)) {
        logErr("gmpCreateAddress(): Startup #0 failed");
        return 0;
    }
    gmMainLoop();
    logMsg("_gmMainLoop: complete");
#ifdef RC_NATIVE_RENDER
    nperfExit("the main loop");
#endif
    luaModsTerm();                  /* modern: the mods' Lua scripts closed (their textures, sounds) */
    gmShutdown();
    logLevel(0, "gmcWriteConfigCRS(): Start saving\n");    /* 0x48b8e5: the configuration (rebuild: into Saves) */
    cfgSaveCrs();
    logLevel(0, "gmcWriteConfigCRS(): Complete\n");
    videoTerm();
    gmpDestroyAddress(GMP_ID_DLL, 0);
    logLevel(0, "Destroy SYSTEMDLL(): Complete\n");
    gmpTerm();
    logLevel(0, "gmpTerm(): Complete\n");
#ifdef RC_NATIVE_RENDER
    nperfExit("the scripts, the configuration, gmpTerm");
#endif
    tioTerm();
    modsTerm();
    logLevel(0, "tioTerm(): Complete\n");
    gmTermWnd();
    logLevel(0, "_gmTermWnd(): Complete\n");
#ifdef RC_NATIVE_RENDER
    nperfExit("the files, the window");
#endif
    discordTerm();                  /* modern: the worker stops, the pipe closes (before the log does) */
    devTerm();                      /* modern: the developer console closes */
#ifdef _WIN32
    CoUninitialize();
#endif
#ifdef RC_NATIVE_RENDER
    nperfExit("Discord, the console, COM");
#endif
    logClose();
    return 0;
}

#ifdef _WIN32
/* debug aid (not in the original): an unhandled exception goes into the log with its address as an offset into
 * the exe, to be looked up in out\RcCarsRe.map */
static LONG WINAPI crashFilter(EXCEPTION_POINTERS *ep)
{
    ULONG_PTR addr = (ULONG_PTR)ep->ExceptionRecord->ExceptionAddress;
    HMODULE mod = NULL;
    char name[MAX_PATH] = "?";
    if (GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
                           (LPCSTR)addr, &mod))
        GetModuleFileNameA(mod, name, sizeof(name));
    logLevel(0, "Crash: exception 0x%08x at %s+0x%llx (access 0x%llx)\n", ep->ExceptionRecord->ExceptionCode,
             strrchr(name, '\\') ? strrchr(name, '\\') + 1 : name, (unsigned long long)(addr - (ULONG_PTR)mod),
             ep->ExceptionRecord->NumberParameters > 1
                 ? (unsigned long long)ep->ExceptionRecord->ExceptionInformation[1] : 0ull);
    padResetAll("crash");           /* (modern: the gamepads handed back, gamepad.c) */
    logClose();
    return EXCEPTION_CONTINUE_SEARCH;
}

/* @ 0x48b5b0 */
int WINAPI WinMain(HINSTANCE hInst, HINSTANCE prev, LPSTR cmd, int show)
{
    (void)prev;
    (void)show;
    g_hInstance = hInst;
    SetUnhandledExceptionFilter(crashFilter);
#ifdef RC_NATIVE_RENDER
    {
        int r = gmMain(cmd);
        if (njobsLeft())            /* (native renderer: workers still run; the log and the saves are closed, nothing to wait for) */
            TerminateProcess(GetCurrentProcess(), (UINT)r);
        return r;
    }
#else
    return gmMain(cmd);
#endif
}
#else
/* (Linux) the program entry: the arguments joined into WinMain's command line (quoted when they have blanks) */
int main(int argc, char **argv)
{
    static char cmd[4096];
    int i;
    size_t n = 0;
    for (i = 1; i < argc && n + strlen(argv[i]) + 4 < sizeof(cmd); i++)
        n += (size_t)snprintf(cmd + n, sizeof(cmd) - n, strchr(argv[i], ' ') ? "%s\"%s\"" : "%s%s", i > 1 ? " " : "",
                              argv[i]);
    platCrashInstall();             /* (Linux diagnostics) fatal signals -> game_dbg.log with a backtrace */
    return gmMain(cmd);
}
#endif
