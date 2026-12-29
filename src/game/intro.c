/* Intro video (0x4a1da0 - 0x4a3120): Scripts\intro1.ini names the file (Tracks\Intro.dat, MPEG-1 640x480) and up
 * to 4 parts (start / end seconds, end < 0 = to the end); DirectShow plays them in the main window, which is
 * resized to an 800x600 client area, or full screen when VIDEO_RunInWindow is 0. Esc skips; the graph's
 * EC_COMPLETE arrives as window message 0x8064.
 * Modern: when the main window is borderless (covers the monitor) it is not resized, the video plays in it
 * with the picture's aspect kept and centred (black bars), instead of stretched.
 * Modern (user report 2026-11-15): a pad's A / Cross, B / Circle or Start / Options skips the playing part like Esc,
 * one part per press (gamepad.c padIntroSkip). */
#define COBJMACROS
#include <ctype.h>
#ifndef RCRE_PLAT_SDL
#include <dshow.h>
#else
/* (SDL3 / Linux builds) the video through pl_mpeg into the window's surface: src\game\introvid_sdl.c */
#include <windows.h>
#include <SDL3/SDL.h>
#include "introvid.h"
#include "plat.h"
#endif
#include "gm.h"
#include "gmscript.h"
#include "gmp.h"
#include "mem.h"
#include "modern.h"
#include "modfs.h"
#include "gamepad.h"

#define WM_GRAPHNOTIFY 0x8064

int g_introState;                   /* 0x149a73c */

#ifndef RCRE_PLAT_SDL
static IGraphBuilder *s_graph;      /* 0x149a69c */
static IVideoWindow *s_vw;          /* 0x149a6a0 */
static IMediaEventEx *s_me;         /* 0x149a6a4 */
static IMediaControl *s_mc;         /* 0x149a6a8 */
static IBasicAudio *s_ba;           /* 0x149a6ac */
static IMediaSeeking *s_ms;         /* 0x149a6b0 */
static OAHWND s_drain;              /* 0x149a6b4 message drain saved while full screen */
#endif
static int s_fullscreen;            /* 0x149a6b8 */
static volatile int s_done;         /* 0x149a6bc */
static int s_mode;                  /* 0x149a6c0 1 = full screen requested, 0 = window, 2 = ask the renderer */
static int s_opened;                /* 0x149a6c4 */
static int s_windowed = 1;          /* 0x56ba8c */

static struct { LONGLONG start, stop; } s_parts[4];   /* 0x149a6c8 */
static char s_introName[32];        /* 0x149a714 */
static int s_introNum;              /* 0x149a734 */
static int s_introCur;              /* 0x149a738 */

#ifdef RCRE_PLAT_SDL
/* @ 0x4a21c0 (SDL3 / Linux)  the window to 800 x 600 (DPI scaled) unless borderless, as the original */
static int videoInit(int mode)
{
    SDL_Window *w = (SDL_Window *)platSdlWindow();
    (void)s_opened, (void)s_windowed, (void)s_fullscreen;
    s_mode = mode;
    if (!modernBorderless() && w)
        SDL_SetWindowSize(w, modernScale(g_hWnd, 800), modernScale(g_hWnd, 600));
    if (!vsdlInit())
        return 0;
    s_done = 0;
    g_gameFlags |= 0x100;
    return 1;
}

/* @ 0x4a1fa0 (SDL3 / Linux)  the file (a mod's first), SoundBkVolume's level as the original's IBasicAudio volume */
static int videoOpen(const char *path)
{
    int vol;
    char disk[MAX_PATH];
    if (!path)
        return 0;
    if (modsDiskPath(path, disk, 0))    /* modern: a mod's video (modfs.c) */
        path = disk;
    if (!cfgGetInt("Sound", "SoundBkVolume", &vol))
        vol = 100;
    vol = (int)(((double)vol - 100.0f) * 40.0f);        /* 0..100 -> -4000..0 (1/100 dB) */
    if (vol > 0)
        vol = 0;
    else if ((float)vol <= -3999.0f)
        vol = -10000;
    if (g_modern.mute)              /* (modern: the command line's -mute) */
        vol = -10000;
    if (!vsdlOpen(path, vol))
        return 0;
    s_done = 0;
    s_opened = 1;
    return 1;
}

/* @ 0x4a1e70 (SDL3 / Linux)  play [start, stop) in 100 ns units; stop < 0 or past the end = to the end */
static int videoPlayPart(LONGLONG start, LONGLONG stop)
{
    if (!s_opened)
        return 0;
    s_done = 0;
    return vsdlPlayPart(start > 0 ? (double)start / 1e7 : 0.0, stop >= 0 ? (double)stop / 1e7 : -1.0);
}

static void videoOnGraphEvent(void)
{
}

/* @ 0x4a24a0 / 0x4a24b0 */
static void videoSkip(void)
{
    s_done = 1;
    vsdlSkip();
}

static int videoIsDone(void)
{
    return s_done || vsdlTick();    /* (the decoding and the picture happen here, every frame of state 3) */
}

/* @ 0x4a2350 (SDL3 / Linux) */
void videoTerm(void)
{
    vsdlTerm();
    s_opened = 0;
    g_gameFlags &= ~0x100u;
}

static void videoForwardMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    (void)hwnd, (void)msg, (void)wp, (void)lp;
}
#else
/* @ 0x4a24c0 */
static int videoQueryWindowed(int *windowed)
{
    if (s_mode != 2) {
        *windowed = s_mode != 1;
        return 1;
    }
    *windowed = 1;                  /* the renderer query 0x46f6a0's window flag: the rebuild's display is always
                                     * a window (render\rhw.c rhwConfig) */
    return 1;
}

/* @ 0x4a21c0 */
static int videoInit(int mode)
{
    RECT r;
    DWORD style, exStyle;
    s_mode = mode;
    if (!modernBorderless()) {
        GetClientRect(g_hWnd, &r);
        r.right = r.left + modernScale(g_hWnd, 800);    /* modern: DPI scaled, original 800 x 600 */
        r.bottom = r.top + modernScale(g_hWnd, 600);
        style = GetWindowLongA(g_hWnd, GWL_STYLE);
        exStyle = GetWindowLongA(g_hWnd, GWL_EXSTYLE);
        AdjustWindowRectEx(&r, style, FALSE, exStyle);
        SetWindowPos(g_hWnd, NULL, 0, 0, r.right - r.left, r.bottom - r.top,
                     SWP_FRAMECHANGED | SWP_NOZORDER | SWP_NOMOVE);
    }
    if (!videoQueryWindowed(&s_windowed))
        return 0;
    if (FAILED(CoCreateInstance(&CLSID_FilterGraph, NULL, CLSCTX_INPROC, &IID_IGraphBuilder, (void **)&s_graph)))
        return 0;
    if (FAILED(IGraphBuilder_QueryInterface(s_graph, &IID_IVideoWindow, (void **)&s_vw)))
        return 0;
    if (FAILED(IGraphBuilder_QueryInterface(s_graph, &IID_IMediaEventEx, (void **)&s_me)))
        return 0;
    if (FAILED(IGraphBuilder_QueryInterface(s_graph, &IID_IMediaControl, (void **)&s_mc)))
        return 0;
    if (FAILED(IGraphBuilder_QueryInterface(s_graph, &IID_IBasicAudio, (void **)&s_ba)))
        return 0;
    if (FAILED(IGraphBuilder_QueryInterface(s_graph, &IID_IMediaSeeking, (void **)&s_ms)))
        return 0;
    s_done = 0;
    g_gameFlags |= 0x100;
    return 1;
}

/* the video window in the client area: the original stretches it over the area (0x4a1fa0 / 0x4a1e70 one pixel
 * short, 0x4a1da0 exact); borderless keeps the picture's aspect, centred */
static HRESULT videoPlace(int exact)
{
    RECT r, f;
    long w = 0, h = 0;
    IBasicVideo *bv;
    GetClientRect(g_hWnd, &r);
    if (!modernBorderless()) {
        if (exact)
            return IVideoWindow_SetWindowPosition(s_vw, r.left, r.top, r.right, r.bottom);
        return IVideoWindow_SetWindowPosition(s_vw, 0, 0, r.right - 1, r.bottom - 1);
    }
    if (SUCCEEDED(IGraphBuilder_QueryInterface(s_graph, &IID_IBasicVideo, (void **)&bv))) {
        if (FAILED(IBasicVideo_GetVideoSize(bv, &w, &h)))
            w = h = 0;
        IBasicVideo_Release(bv);
    }
    if (w <= 0 || h <= 0) {
        w = 4;
        h = 3;
    }
    modernFitAspect(&r, (int)w, (int)h, &f);
    return IVideoWindow_SetWindowPosition(s_vw, f.left, f.top, f.right - f.left, f.bottom - f.top);
}

/* @ 0x4a2540 */
static int videoEnterFullscreen(int remember)
{
    long full;
    if (FAILED(IVideoWindow_get_FullScreenMode(s_vw, &full)))
        return 0;
    if (full)
        return 1;
    if (FAILED(IVideoWindow_get_MessageDrain(s_vw, &s_drain)))
        return 0;
    if (FAILED(IVideoWindow_put_MessageDrain(s_vw, (OAHWND)g_hWnd)))
        return 0;
    if (FAILED(IVideoWindow_put_FullScreenMode(s_vw, OATRUE))) {
        IVideoWindow_put_MessageDrain(s_vw, s_drain);
        return 0;
    }
    if (remember)
        s_fullscreen = 1;
    return 1;
}

/* @ 0x4a25f0 */
static int videoLeaveFullscreen(int forget)
{
    long full;
    if (FAILED(IVideoWindow_get_FullScreenMode(s_vw, &full)))
        return 0;
    if (!forget || s_fullscreen) {
        if (FAILED(IVideoWindow_put_FullScreenMode(s_vw, OAFALSE)))
            return 0;
        if (FAILED(IVideoWindow_put_MessageDrain(s_vw, s_drain)))
            return 0;
        IVideoWindow_SetWindowForeground(s_vw, OATRUE);
        UpdateWindow(g_hWnd);
        SetForegroundWindow(g_hWnd);
        SetFocus(g_hWnd);
        if (forget)
            s_fullscreen = 0;
    }
    return 1;
}

/* @ 0x4a1fa0 */
static int videoOpen(const char *path)
{
    WCHAR *wide;
    RECT r;
    LONGLONG pos;
    HRESULT hr;
    int len, vol;
    char disk[MAX_PATH];
    if (!path)
        return 0;
    if (modsDiskPath(path, disk, 0))    /* modern: a mod's video (modfs.c) */
        path = disk;
    len = lstrlenA(path) + 1;
    wide = (WCHAR *)memCalloc(len, 2);
    if (!wide)
        return 0;
    MultiByteToWideChar(CP_ACP, 0, path, -1, wide, len);
    IMediaControl_Stop(s_mc);
    hr = IGraphBuilder_RenderFile(s_graph, wide, NULL);
    memFree(wide);
    if (FAILED(hr))
        return 0;
    if (!GetClientRect(g_hWnd, &r) || IsRectEmpty(&r))
        return 0;
    ShowWindow(g_hWnd, SW_SHOW);
    if (FAILED(IVideoWindow_put_Owner(s_vw, (OAHWND)g_hWnd)))
        return 0;
    if (FAILED(IVideoWindow_put_WindowStyle(s_vw, WS_CHILD | WS_CLIPSIBLINGS)))
        return 0;
    if (FAILED(IMediaEventEx_SetNotifyWindow(s_me, (OAHWND)g_hWnd, WM_GRAPHNOTIFY, 0)))
        return 0;
    if (FAILED(IMediaSeeking_SetTimeFormat(s_ms, &TIME_FORMAT_MEDIA_TIME)))
        return 0;
    if (!cfgGetInt("Sound", "SoundBkVolume", &vol))
        vol = 100;
    vol = (int)(((double)vol - 100.0f) * 40.0f);        /* 0..100 -> -4000..0 (1/100 dB) */
    if (vol > 0)
        vol = 0;
    else if ((float)vol <= -3999.0f)
        vol = -10000;
    if (g_modern.mute)              /* (modern: the command line's -mute) */
        vol = -10000;
    if (FAILED(IBasicAudio_put_Volume(s_ba, vol)))
        return 0;
    if (FAILED(videoPlace(0)))
        return 0;
    IVideoWindow_put_Visible(s_vw, OATRUE);
    pos = 0;
    if (IMediaSeeking_SetPositions(s_ms, &pos, AM_SEEKING_AbsolutePositioning, NULL, AM_SEEKING_NoPositioning) != S_OK)
        return 0;
    if (!s_windowed)
        videoEnterFullscreen(1);
    s_done = 0;
    s_opened = 1;
    return 1;
}

/* @ 0x4a1e70  play [start, stop) in 100 ns units; stop < 0 or past the end = to the end */
static int videoPlayPart(LONGLONG start, LONGLONG stop)
{
    LONGLONG cur, end, dur;
    if (!s_opened)
        return 0;
    IMediaControl_Stop(s_mc);
    cur = start >= 0 ? start : 0;
    if (IMediaSeeking_GetDuration(s_ms, &dur) != S_OK)
        dur = 0;
    end = stop >= 0 && stop < dur ? stop : dur;
    if (IMediaSeeking_SetPositions(s_ms, &cur, AM_SEEKING_AbsolutePositioning, &end, AM_SEEKING_AbsolutePositioning) != S_OK)
        return 0;
    if (FAILED(IMediaControl_Run(s_mc)))
        return 0;
    s_done = 0;
    if (s_fullscreen)
        videoPlace(0);
    return 1;
}

/* @ 0x4a2430 */
static void videoOnGraphEvent(void)
{
    long code;
    LONG_PTR p1, p2;
    while (SUCCEEDED(IMediaEventEx_GetEvent(s_me, &code, &p1, &p2, 0))) {
        if (code == EC_COMPLETE)
            s_done = 1;
        IMediaEventEx_FreeEventParams(s_me, code, p1, p2);
    }
}

/* @ 0x4a24a0 / 0x4a24b0 */
static void videoSkip(void)
{
    s_done = 1;
}

static int videoIsDone(void)
{
    return s_done;
}

/* @ 0x4a2350 */
void videoTerm(void)
{
    if (s_fullscreen) {
        videoLeaveFullscreen(1);
        s_fullscreen = 0;
    }
    if (s_ms) {
        IMediaSeeking_Release(s_ms);
        s_ms = NULL;
    }
    if (s_ba) {
        IBasicAudio_Release(s_ba);
        s_ba = NULL;
    }
    if (s_me) {
        IMediaEventEx_SetNotifyWindow(s_me, 0, 0, 0);
        IMediaEventEx_Release(s_me);
        s_me = NULL;
    }
    if (s_mc) {
        IMediaControl_Stop(s_mc);
        IMediaControl_Release(s_mc);
        s_mc = NULL;
    }
    if (s_vw) {
        IVideoWindow_put_Visible(s_vw, OAFALSE);
        IVideoWindow_put_Owner(s_vw, 0);
        IVideoWindow_Release(s_vw);
        s_vw = NULL;
    }
    if (s_graph) {
        IGraphBuilder_Release(s_graph);
        s_graph = NULL;
    }
    s_opened = 0;
    g_gameFlags &= ~0x100u;
}

/* @ 0x4a1da0  keep the video window in place and let it see the owner's messages */
static void videoForwardMsg(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if ((msg == WM_MOVE || msg == WM_SIZE) && s_vw)
        videoPlace(1);
    if (!s_vw)
        return;
    switch (msg) {
    case WM_DESTROY:
    case WM_MOVE:
    case WM_SIZE:
    case WM_CLOSE:
    case WM_GETMINMAXINFO:
    case WM_KEYDOWN:
    case WM_COMMAND:
    case WM_GRAPHNOTIFY:
        IVideoWindow_NotifyOwnerMessage(s_vw, (OAHWND)hwnd, msg, wp, lp);
        break;
    }
}

#endif

/* @ 0x4a3000  0 = not handled, 1 = handled (default processing follows), 2 = handled, return *result */
int videoHook(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp, LRESULT *result)
{
    if (g_gameFlags & 0x100)
        videoForwardMsg(hwnd, msg, wp, lp);
    if (msg < 0x409) {
        if (msg == WM_KEYDOWN) {
            if ((g_gameFlags & 0x100) && toupper((int)wp) == VK_ESCAPE && 1 < g_introState && g_introState < 4) {
                videoSkip();
                return 1;
            }
        }
        if ((msg >= WM_MOUSEMOVE && msg <= WM_RBUTTONUP) || msg == WM_MOUSEWHEEL) {    /* to 'GMSI' as 0x79 (the
                                                                                 * wheel: modern, gmsi.c) */
            MSG m;
            memset(&m, 0, sizeof(m));
            m.hwnd = hwnd;
            m.message = msg;
            m.wParam = wp;
            m.lParam = lp;
            gmpSendMsgId(GMP_FOURCC('G', 'M', 'S', 'I'), 0, 0x79, &m, NULL);
        }
        /* 0x408 (a dialog command) comes with the dialogs that use it */
    } else if (msg == WM_GRAPHNOTIFY && (g_gameFlags & 0x100)) {
        videoOnGraphEvent();
        *result = 0;
        return 2;
    }
    return 0;
}

/* @ 0x4a3120  game event 0xf, called every frame until it returns 1 */
int introStep(void)
{
    INIFILE *ini;
    char path[MAX_PATH], key[8];
    float t[2];
    int v, i;
    switch (g_introState) {
    case 0:
        g_fps = 10;
        g_introState = 1;
        return -1;
    case 1:
        if ((cfgGetInt(NULL, "AutoRunIntro", &v) && v == 0) || g_modern.noVideo) {   /* modern: -novid */
            g_introState = 0xd;
            return 1;
        }
        /* the DVD build reads intro1.ini; the Steam build reads intro.ini, the only one in its RCCars.pack */
        ini = gmcFindScript(pathScript("intro1.ini", path) ? "intro1.ini" : "intro.ini");   /* 0x4875a0 */
        if (!ini) {
            g_introState = 5;
            return -1;
        }
        if (iniGetString(ini, "INTRO_INFO", "introName", sizeof(s_introName), s_introName) != -1 &&
            iniGetInt(ini, "INTRO_INFO", "introNum", &s_introNum) != -1 && s_introNum > 0) {
            if (s_introNum > 4)
                s_introNum = 4;
            for (i = 0; i < s_introNum; i++) {
                _snprintf(key, sizeof(key), "part_%d", i + 1);
                if (iniGetFloats(ini, "INTRO_INFO", key, 2, t) == -1)
                    t[0] = t[1] = 0.0f;
                s_parts[i].start = (LONGLONG)(t[0] * 1e7);
                s_parts[i].stop = 0.0f <= t[1] ? (LONGLONG)(t[1] * 1e7) : -1;
            }
            s_introCur = 0;
            v = 0;
            cfgGetInt("Video", "VIDEO_RunInWindow", &v);
            if (modernBorderless())     /* modern: the window already covers the screen */
                v = 1;
            if (videoInit(v == 0)) {
                pathMake("Track", s_introName, path);
                logLevel(5, "Intro: %s, %i part(s), %s\n", path, s_introNum,
                         modernBorderless() ? "borderless" : v ? "in window" : "full screen");
                if (!videoOpen(path)) {
                    g_introState = 5;
                    return -1;
                }
                break;
            }
        }
        g_introState = 5;
        return -1;
    case 2:
        if (!videoPlayPart(s_parts[s_introCur].start, s_parts[s_introCur].stop)) {
            logLevel(5, "Intro: part %i failed to start\n", s_introCur + 1);
            g_introState = 4;
            return -1;
        }
        logLevel(5, "Intro: part %i playing\n", s_introCur + 1);
        break;
    case 3:
        if (g_modern.gamepad && padIntroSkip())     /* (modern: a pad's A / B / Start as the Esc above, gamepad.c) */
            videoSkip();
        if (!videoIsDone())
            return -1;
        logLevel(5, "Intro: part %i done\n", s_introCur + 1);
        g_introState++;
        return -1;
    case 4:
        s_introCur++;
        g_introState = s_introCur < s_introNum ? 2 : 5;
        return -1;
    case 5:
        videoTerm();
        logLevel(5, "Intro: finished\n");
        break;
    case 6: case 7: case 8: case 9: case 10: case 11: case 12:
        g_introState++;
        return -1;
    case 0xd:
        return 1;
    default:
        return 0;
    }
    g_introState++;
    return -1;
}
