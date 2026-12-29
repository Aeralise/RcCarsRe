/* The engine's renderer start (0x48e870 - 0x48fda0): the driver choice of _GM_INIT_HWDRIVER (0x48f4e0), the
 * hardware settings of _GM_INIT_HARDWARE (0x48f130), the 'GRND' system address (0x48ef10) whose GMP_TIMER runs the
 * loading machine (0x48f640: texture folders, hardware start, options, window position, 2D screen size,
 * preloaded textures) and the 2D system of _GM_INIT_REND_SYS (0x48f350). */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gmview.h"
#include "rend.h"
#include "rhw.h"
#include "modern.h"
#include "font.h"
#include "net.h"
#include "plat.h"
#include "gmrovl.h"

static int s_loadState;             /* 0x148fe08 0: idle, 1: failed, 2..0xb loading */
static int s_preload;               /* 0x148fde4 the startup's call: load the preload textures and finish */
static int s_idle;                  /* 0x148fe30 gmp is idle while loading */
static RHWDRIVER *s_driver;         /* 0x148fe20 */
static RHWMODE *s_mode;             /* 0x148fe1c */
static unsigned s_options;          /* 0x148fe0c */
TEXTURE *g_texCubeRacer;            /* 0x7ddb2c the cars' environment map (drv3d.c) */
static int s_lastError;             /* 0x1476594 the driver's start error */

/* @ 0x48e870  the texture manager's error procedure (the original also shows CRSFailLoad) */
static void texError(TEXTURE *t, int error)
{
    logMsg("ERROR: txmLoadTex(): unable to load %s\n (error %i)", t ? t->name : "", error);
}

/* @ 0x48fda0  check procedure of texLoadAll: the lightmap brightness (VIDEO_LMBrightness) of pictures with state
 * 0x800 is applied here; lightmaps come with the tracks */
int gmTexCheck(TEXTURE *t, int op)
{
    (void)t;
    (void)op;
    return 1;
}

/* game event 9 (_GM_INIT_RENDER): renderer, renderer driver hook (0x45c0a0), texture manager */
int gmInitRender(void)
{
    int r = rendInit(2000);
    /* (500 in the original; rebuild: 4000 since 2026-12-04 - a PS2 level of the extension mod alone brings ~380, with
     * the mods' cars, skins and the menus the 500 filled up and a map's load stopped at SCAN_TEX, error code 24, "the
     * game got stuck loading another map" in a player's report) */
    int t = texInit(texError, 4000);
    return r && t;
}

/* game event 0x17 (the shutdown of _GM_INIT_RENDER) */
void gmTermRender(void)
{
    rendTerm();
    texTerm();
}

/* @ 0x48f120 */
int gmHwBusy(void)
{
    return s_loadState != 0;
}

/* @ 0x48f600 */
float gmScreenAspect(void)
{
    return 1.3333334f;
}

/* @ 0x48f4e0  _GM_INIT_HWDRIVER: the driver of the configuration. With ask the original shows the DLL's video
 * settings dialog (CRSGameInitHWR) until a usable driver is chosen, or on Shift; the startup passes 0. */
int gmHwDriver(int ask)
{
    RHWDRIVER **list, *drv;
    RHWMODE *mode;
    unsigned flags;
    (void)ask;
    if (!rhwGetDrivers(&list))
        return 0;
    if (rhwConfig(&drv, &mode, &flags) && rhwSelectDriver(drv->name))
        return 1;
    return 0;
}

/* @ 0x48f310 */
void gmStopHardware(void)
{
    if (s_loadState)
        s_loadState = 0;
    if (s_idle) {
        gmpClearGMPIdle();
        s_idle = 0;
    }
    if (rhwIsActive())
        rhwTermHW();
}

/* @ 0x48f130  _GM_INIT_HARDWARE (resume 1: after a GMP_SYSTEM_RESUME or Alt+Enter, all textures again) */
int gmHardware(int resume)
{
    RHWDRIVER *drv;
    RHWMODE *mode;
    unsigned flags, options;
    int v, refresh = 0;
    if (!rhwConfig(&drv, &mode, &flags))
        return 0;
    options = (flags & RHWF_WINDOW) ? RHWO_WINDOW : 0;
    if (g_devMode && cfgGetInt("Video", "VIDEO_FrontBuf", &v) && v)
        options |= RHWO_FRONTBUF;
    if (cfgGetInt("Video", "VIDEO_TripleBuf", &v) && v)
        options |= RHWO_TRIPLEBUF;
    if (cfgGetInt(NULL, "VIDEO_VSync", &v) && v)
        options |= RHWO_VSYNC;
    if (cfgGetInt(NULL, "VIDEO_ForceRefreshRate", &v) && v)
        refresh = v;
    if (s_driver != drv || s_mode != mode || s_options != options)
        gmStopHardware();
    if (!rhwIsActive()) {
        if (s_driver != drv) {
            s_driver = drv;
            if (!rhwSelectDriver(drv->name))
                return 0;
        }
        if (s_mode != mode || s_options != options) {
            s_mode = mode;
            s_options = options;
        }
        if (refresh)
            mode->refresh = refresh;
        if (!rhwSetMode(mode, g_hWnd, options))
            return 0;
    }
    s_loadState = 2;
    s_preload = !resume;
    if (!s_idle) {
        gmpSetGMPIdle();
        s_idle = 1;
    }
    cfgGetInt("Video", "FPS_Limit", (int *)&g_fps);
    return 1;
}

static int videoFlag(const char *section, const char *name)
{
    int v;
    return cfgGetInt(section, name, &v) && v;
}

/* GRND state 4: the hardware, the options of the VIDEO settings, the window on the driver's monitor */
static int startHardware(int *error)
{
    unsigned on = RHWO_BILINEAR, off = 0;
    int v;
    RECT r;
    LONG style, exStyle;
    if (!rhwIsActive() && !rhwInitHW()) {
        *error = s_lastError;       /* 0x4901e0: the driver's error as a message */
        return 0;
    }
    /* 0x43fb20 / 0x440420: message 0x8b to the active screen comes with the interface */
    rhwClearBackBuffer(1, 1, 0);
    rhwSwapBuffers(0, 0);
    rhwClearBackBuffer(1, 1, 0);
    if (videoFlag(NULL, "VIDEO_WBuf"))
        on |= RHWO_WBUF;
    else
        off |= RHWO_WBUF;
    if (videoFlag(NULL, "VIDEO_MultiStage"))
        on |= RHWO_MULTISTAGE;
    else
        off |= RHWO_MULTISTAGE;
    if (videoFlag(NULL, "VIDEO_MipMaps"))
        on |= RHWO_MIPMAPS;
    else
        off |= RHWO_MIPMAPS;
    if (videoFlag(NULL, "VIDEO_Anisotropy"))
        on |= RHWO_ANISOTROPY;
    else
        off |= RHWO_ANISOTROPY;
    if (videoFlag(NULL, "VIDEO_MipMapFilter"))
        on |= RHWO_MIPFILTER;
    else
        off |= RHWO_MIPFILTER;
    if (videoFlag(NULL, "VIDEO_UseFog") && videoFlag("Video", "VIDEO_Fog"))
        on |= RHWO_FOG;
    else
        off |= RHWO_FOG;
    if (videoFlag("Video", "VIDEO_LightMaps"))
        on |= RHWO_LIGHTMAPS;
    else
        off |= RHWO_LIGHTMAPS;
    if (videoFlag("Video", "VIDEO_Light"))
        on |= RHWO_LIGHT;
    else
        off |= RHWO_LIGHT;
    if (videoFlag("Video", "VIDEO_EnvMap"))
        on |= RHWO_ENVMAP;
    else
        off |= RHWO_ENVMAP;
    if (videoFlag(NULL, "Tex_Compress"))
        on |= RHWO_TEXCOMPRESS;
    else
        off |= RHWO_TEXCOMPRESS;
    rhwSetOptions(on, 1);
    rhwSetOptions(off, 0);
    /* REND_Ind (indexed polygons, 0x456fb0 / 0x456fc0) comes with the 3D */
    if (videoFlag(NULL, "Gamma_Changes") && cfgGetInt("Video", "VIDEO_Gamma", &v))
        rhwSetGamma((float)v * 0.01f);
#ifdef RCRE_PLAT_SDL
    /* (SDL3 build, plat_sdl.c) the client area itself is placed: the mode's size at the monitor's corner (full
     * screen, on top) or at the corner + -instance N's offset (in a window; Win32 puts the frame's corner there) */
    (void)r;
    (void)style;
    (void)exStyle;
    rhwClearBackBuffer(1, 1, 0);
    if (!(s_mode->options & RHWO_WINDOW))
        platSdlPlace(s_driver->monitorLeft, s_driver->monitorTop, s_mode->width, s_mode->height, 1);
    else
        platSdlPlace(s_driver->monitorLeft + g_netCfg.winX, s_driver->monitorTop + g_netCfg.winY, s_mode->width,
                     s_mode->height, 0);
#else
    r.left = s_driver->monitorLeft;
    r.top = s_driver->monitorTop;
    r.right = r.left + s_mode->width;
    r.bottom = r.top + s_mode->height;
    style = GetWindowLongA(g_hWnd, GWL_STYLE);
    exStyle = GetWindowLongA(g_hWnd, GWL_EXSTYLE);
    AdjustWindowRectEx(&r, (DWORD)style, FALSE, (DWORD)exStyle);
    rhwClearBackBuffer(1, 1, 0);
    if (!(s_mode->options & RHWO_WINDOW))
        SetWindowPos(g_hWnd, HWND_TOPMOST, r.left, r.top, r.right - r.left, r.bottom - r.top, SWP_SHOWWINDOW);
    else
        MoveWindow(g_hWnd, s_driver->monitorLeft + g_netCfg.winX, s_driver->monitorTop + g_netCfg.winY,
                   r.right - r.left, r.bottom - r.top, TRUE);  /* (modern: -instance N's window position) */
#endif
    if (g_texCubeRacer) {
        if (!videoFlag("Video", "VIDEO_EnvMap")) {
            if (g_texCubeRacer->state & TEXS_UPLOADED)
                texUnload(g_texCubeRacer);
            g_texCubeRacer->flags |= TEXF_MANUAL;
            return 1;
        }
        g_texCubeRacer->flags &= ~TEXF_MANUAL;
        if (!(g_texCubeRacer->state & TEXS_UPLOADED))
            texLoad(g_texCubeRacer, NULL);
    }
    return 1;
}

/* @ 0x48f640 state 6 (0x48f8d5 .. 0x48f9ee): after the texture folders were set again (state 2, VIDEO_TexQual)
 *  - with VIDEO_LightMaps on: a lightmap with its own copy (state 0x800, TEXTURE.copy +0x70) whose brightness
 *    (+0x5c) is not VIDEO_LMBrightness takes the new value and is unloaded (texUnload 0x46e020);
 *  - every lightmap (state 0x10) is TEXF_MANUAL while VIDEO_LightMaps is off, loadable while it is on;
 *  - every uploaded texture without a kept picture (+0x6c == 0) that is found in a folder (0x46d8f0) other than
 *    the one it came from (+0x30) is unloaded and its picture dropped (0x46e0b0(t, 0, 0)); states 7 and 10
 *    (texLoadAll 0x46df90) read it from the new folder. Pictures kept in memory (the databases' embedded GLTX, the
 *    recoloured stones' textures are the same entries) are not touched. A modern texture depth companion
 *    (texdepth.c) belongs to the hardware texture: it goes with texUnload and is made again at the upload.
 * (The original leaves the brightness uninitialised when VIDEO_LMBrightness is missing; here nothing changes then.) */
static int reloadChanged(void)
{
    TEXTURE *t;
    int i, lm = 0, lmb = 0, q, n = 0;
    if (cfgGetInt("Video", "VIDEO_LightMaps", &lm) && lm && cfgGetInt("Video", "VIDEO_LMBrightness", &lmb))
        for (i = 0; (t = texGetByIndex(i)) != NULL; i++)
            if ((t->state & 0x800) && t->lmBrightness != lmb && t->copy) {
                t->lmBrightness = lmb;
                texUnload(t);
            }
    lm = 0;
    cfgGetInt("Video", "VIDEO_LightMaps", &lm);
    for (i = 0; (t = texGetByIndex(i)) != NULL; i++) {
        if (t->state & 0x10) {
            if (!lm)
                t->flags |= TEXF_MANUAL;
            else
                t->flags &= ~TEXF_MANUAL;
        }
        if ((t->state & TEXS_UPLOADED) && !t->pic && texFindFile(t->name, &q) && t->source != q) {
            logLevel(6, "GRND: %s: folder quality %i -> %i, flags %x state %x\n", t->name, t->source, q, t->flags,
                     t->state);
            texUnload(t);
            texSetPicture(t, NULL, 0);
            n++;
        }
    }
    logLevel(5, "GRND: %i texture(s) from another folder now, read again (0x48f640 state 6)\n", n);
    return 1;
}

/* @ 0x48f640  one state per GMP_TIMER; 0: failed (*error: the message) */
static int loadStep(int *error)
{
    int next = s_loadState + 1, q, i;
    unsigned size[2];
    const char *dir;
    char lang[MAX_PATH];
    *error = 0;
    switch (s_loadState) {
    case 1:
        return 1;
    case 2:                         /* texture folders: the base folder, then the quality folders, best first */
        s_loadState = next;
        q = 0;
        cfgGetInt("Video", "VIDEO_TexQual", &q);
        if (g_modern.texQual >= 0)          /* modern: RcCarsRe.ini TexQual (0: the best textures first) */
            q = g_modern.texQual;
        q++;
        texClearPaths();
        _snprintf(lang, sizeof(lang), "%s\\%s", g_langDir, g_langName);   /* tfsAddPath: Language\<name> */
        lang[sizeof(lang) - 1] = 0;
        texAddPath(lang, -1);
        for (; q >= 0; q--)
            for (i = 0; (dir = pathGet("TXM", i, q)) != NULL; i++)
                texAddPath(dir, q + 1);
        return 1;
    case 4:
        s_loadState = next;
        return startHardware(error);
    case 5:
        s_loadState = next;
        r2dSetScreen(s_mode->width, s_mode->height);
        modernUiScaleUpdate(s_mode->width, s_mode->height);    /* modern: UiScale=auto, before 0x84 below */
        size[0] = (unsigned)s_mode->width;
        size[1] = (unsigned)s_mode->height;
        gmpBroadcastMsg(0x84, size, 0);
        if (!s_preload)
            return 1;
        if (texLoadAll(gmTexCheck, TEXF_PRELOAD) > 0)
            return 0;
        /* fall through */
    case 0xb:
        gmpClearGMPIdle();
        s_idle = 0;
        s_loadState = 0;
        /* the 3D view callbacks 0x710f10 / 0x710f18 (0x490050, 0x4900c0) come with the 3D scene */
        return 1;
    case 6:                         /* lightmap brightness and textures whose folder changed (0x48f8d5 .. 0x48f9ee) */
        s_loadState = next;
        return reloadChanged();
    case 7:
        s_loadState = next;
        return texLoadAll(gmTexCheck, TEXF_PRELOAD) <= 0;
    case 10:
        s_loadState = next;
        q = texLoadAll(gmTexCheck, 0);
        if (q > 0)
            logLevel(5, "GRND: %i texture(s) failed to load (0x48f640 state 10)\n", q);
        return q <= 0;
    }
    s_loadState = next;
    return 1;
}

/* @ 0x48ef10  'GRND': the renderer's system address */
static int grndProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0, error, v;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_TIMER:
        if (s_loadState && !loadStep(&error)) {
            gmFailInit(0x58, error, 1);
            s_loadState = 1;
        }
        return 1;
    case GMP_SYSTEM_STOP:
        gmStopHardware();
        return 1;
    case GMP_SYSTEM_RESUME:
        return gmHardware(1);
    case GMP_RENDER:                /* while loading: the loading progress to the addresses that show it */
        if (s_loadState > 7)
            gmpBroadcastMsg(0x65, NULL, 0xa0);
        return 1;
    case GMP_INIT_APP:
        g_texCubeRacer = texFind("cubemap_racer");
        return 1;
    case GMP_TERM_APP:
        g_texCubeRacer = NULL;
        return 1;
    case 0x88:                      /* Alt+Enter: the hardware again with the settings that changed */
        if (cfgGetInt(NULL, "Alt+Enter", &v) && v && !gmHwBusy() && !gmpFindAddress(GMP_ID_STA, 0) &&
            !gmpFindAddress(GMP_FOURCC('G', 'L', 'O', 'A'), 0) && rhwIsActive()) {
            /* 0x46f9d0(2): the DLL's video settings dialog decides; not rebuilt yet */
        }
        return 1;
    case GMP_CREATE:
    case GMP_DESTROY:
    case GMP_TIMER_CLASS:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
    case 0x84:
        return 1;
    }
    return 0;
}

/* _GM_INIT_SYS_ADDR_RENDER */
int gmCreateGrnd(void)
{
    return gmpCreateAddress(GMP_FOURCC('G', 'R', 'N', 'D'), 0, GMPA_CLASS_TICK, grndProc, NULL, 0x14) != NULL;
}

FONT *g_sysFont;                    /* 0x148fe2c */

/* @ 0x48f350  _GM_INIT_REND_SYS: the 2D system at the mode's size, the system font (albet16, a texture of the
 * database) and the interface addresses '&DSK' 0x2712, '&MSG' 0x2711, '&CON' 10000, '&SCN' 0x2713 (flags
 * 0x2002, their class procedures; they come with the interface classes) */
int gmRendSys(void)
{
    if (!r2dInit(s_mode->width, s_mode->height))
        return 0;
    g_sysFont = fontCreate(0, "English", 1, -2, 2, 6, 16, 16, 0, 0, 0, 0, 15, 15);
    if (!g_sysFont)
        return 0;
    if (!fontLoad(g_sysFont, "albet16", "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789.,-=+:;\"\'()_&*#$[]{}!%^<>\\/\nabcdefghijklmnopqrstuvwxyz", 1)) {
        fontFree(g_sysFont);
        g_sysFont = NULL;
        return 0;
    }
    fontSetDefaultChar(g_sysFont, '.');
    if (!gmrOverlayCreate())            /* '&DSK', '&MSG' (gmrovl.c; '&CON' is not rebuilt) */
        return 0;
    return gmSceneCreateAddress();      /* '&SCN' (the other interface addresses come with their classes) */
}

/* @ 0x48f4a0  the shutdown of _GM_INIT_REND_SYS */
void gmTermRendSys(void)
{
    gmrOverlayTerm();
    if (g_sysFont) {
        fontFree(g_sysFont);
        g_sysFont = NULL;
    }
    r2dTerm();
}
