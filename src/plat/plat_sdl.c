/* The platform layer on SDL3 (new code, not in the original; 2026-11-17; include\plat.h, build_game_sdl.bat).
 * The game's window is an SDL window (SDL_WINDOW_VULKAN; the Vulkan surface in src\render\vksdl.c), its event loop
 * SDL's, and SDL's keyboard / text / mouse / close events become the Win32 messages the engine's window procedure
 * reads (0x48c0c0, gmDispatchMsg in gmwin.c), with the same wParam / lParam layout:
 *   - keys: lParam = 1 | scan code << 16 | extended << 24 | (repeat) 1 << 30 | (up) 3 << 30; the scan code is the
 *     DirectInput (set 1) code of the key from SDL's physical scan code (the table below; the engine's own table
 *     0x49caf0 maps DIK codes to its key codes), wParam a Win32 virtual key (the letters from SDL's layout-aware
 *     key code, as Windows' VK_A .. VK_Z); WM_SYSKEYDOWN / WM_SYSKEYUP while Alt is held and for F10, as Windows.
 *   - characters: SDL's text input (UTF-8) as WM_CHAR bytes of the system code page on Windows; elsewhere
 *     (interim) Latin-1. Backspace / Tab / Enter / Esc also give their WM_CHAR, as TranslateMessage does.
 *   - mouse: WM_MOUSEMOVE / WM_[LRM]BUTTONDOWN / UP, WM_LBUTTONDBLCLK on SDL's second click (the window class has
 *     CS_DBLCLKS), lParam the client pixel position, wParam the MK_* flags; WM_MOUSEWHEEL (screen position).
 *   - the window's close (and SDL_EVENT_QUIT, e.g. a signal) as WM_CLOSE.
 * On Windows the window is a real HWND (g_hWnd), so the modules that are still Win32-only (DirectSound, XInput /
 * HID pads, the intro's DirectShow video, raw input) keep working; posted messages that SDL does not know (WM_INPUT
 * of the game's own raw input registrations, the video's WM_GRAPHNOTIFY and other WM_APP ones) reach the window
 * procedure's game half through SDL's Windows message hook.
 * Interim / not here yet: pads through SDL_Gamepad (the Win32 build's XInput / HID / DirectInput stay), the window's
 * WM_DEVICECHANGE (pad hot plug), the cursor's WM_SETCURSOR (the cursor is hidden by platSdlPump's caller instead). */
#ifdef _WIN32
#include <windows.h>
#endif
#include <stdio.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "plat.h"

#ifdef _WIN32
void __cdecl logMsg(const char *fmt, ...);
#else
void logMsg(const char *fmt, ...);
#endif
int langCharFromUnicode(unsigned cp);   /* (lang.c) */

static SDL_Window *s_win;
static SDL_WindowID s_winId;
static void *s_native;

/* SDL scan code (USB HID usage) -> the DirectInput code (bit 7: extended) and a Win32 virtual key */
typedef struct KEYMAP {
    unsigned char dik, vk;
} KEYMAP;

static const KEYMAP s_keys[SDL_SCANCODE_COUNT] = {
    [SDL_SCANCODE_A] = {0x1e, 'A'}, [SDL_SCANCODE_B] = {0x30, 'B'}, [SDL_SCANCODE_C] = {0x2e, 'C'},
    [SDL_SCANCODE_D] = {0x20, 'D'}, [SDL_SCANCODE_E] = {0x12, 'E'}, [SDL_SCANCODE_F] = {0x21, 'F'},
    [SDL_SCANCODE_G] = {0x22, 'G'}, [SDL_SCANCODE_H] = {0x23, 'H'}, [SDL_SCANCODE_I] = {0x17, 'I'},
    [SDL_SCANCODE_J] = {0x24, 'J'}, [SDL_SCANCODE_K] = {0x25, 'K'}, [SDL_SCANCODE_L] = {0x26, 'L'},
    [SDL_SCANCODE_M] = {0x32, 'M'}, [SDL_SCANCODE_N] = {0x31, 'N'}, [SDL_SCANCODE_O] = {0x18, 'O'},
    [SDL_SCANCODE_P] = {0x19, 'P'}, [SDL_SCANCODE_Q] = {0x10, 'Q'}, [SDL_SCANCODE_R] = {0x13, 'R'},
    [SDL_SCANCODE_S] = {0x1f, 'S'}, [SDL_SCANCODE_T] = {0x14, 'T'}, [SDL_SCANCODE_U] = {0x16, 'U'},
    [SDL_SCANCODE_V] = {0x2f, 'V'}, [SDL_SCANCODE_W] = {0x11, 'W'}, [SDL_SCANCODE_X] = {0x2d, 'X'},
    [SDL_SCANCODE_Y] = {0x15, 'Y'}, [SDL_SCANCODE_Z] = {0x2c, 'Z'},
    [SDL_SCANCODE_1] = {0x02, '1'}, [SDL_SCANCODE_2] = {0x03, '2'}, [SDL_SCANCODE_3] = {0x04, '3'},
    [SDL_SCANCODE_4] = {0x05, '4'}, [SDL_SCANCODE_5] = {0x06, '5'}, [SDL_SCANCODE_6] = {0x07, '6'},
    [SDL_SCANCODE_7] = {0x08, '7'}, [SDL_SCANCODE_8] = {0x09, '8'}, [SDL_SCANCODE_9] = {0x0a, '9'},
    [SDL_SCANCODE_0] = {0x0b, '0'},
    [SDL_SCANCODE_RETURN] = {0x1c, 0x0d}, [SDL_SCANCODE_ESCAPE] = {0x01, 0x1b}, [SDL_SCANCODE_BACKSPACE] = {0x0e, 0x08},
    [SDL_SCANCODE_TAB] = {0x0f, 0x09}, [SDL_SCANCODE_SPACE] = {0x39, 0x20}, [SDL_SCANCODE_MINUS] = {0x0c, 0xbd},
    [SDL_SCANCODE_EQUALS] = {0x0d, 0xbb}, [SDL_SCANCODE_LEFTBRACKET] = {0x1a, 0xdb},
    [SDL_SCANCODE_RIGHTBRACKET] = {0x1b, 0xdd}, [SDL_SCANCODE_BACKSLASH] = {0x2b, 0xdc},
    [SDL_SCANCODE_NONUSHASH] = {0x2b, 0xdc}, [SDL_SCANCODE_SEMICOLON] = {0x27, 0xba},
    [SDL_SCANCODE_APOSTROPHE] = {0x28, 0xde}, [SDL_SCANCODE_GRAVE] = {0x29, 0xc0}, [SDL_SCANCODE_COMMA] = {0x33, 0xbc},
    [SDL_SCANCODE_PERIOD] = {0x34, 0xbe}, [SDL_SCANCODE_SLASH] = {0x35, 0xbf}, [SDL_SCANCODE_CAPSLOCK] = {0x3a, 0x14},
    [SDL_SCANCODE_F1] = {0x3b, 0x70}, [SDL_SCANCODE_F2] = {0x3c, 0x71}, [SDL_SCANCODE_F3] = {0x3d, 0x72},
    [SDL_SCANCODE_F4] = {0x3e, 0x73}, [SDL_SCANCODE_F5] = {0x3f, 0x74}, [SDL_SCANCODE_F6] = {0x40, 0x75},
    [SDL_SCANCODE_F7] = {0x41, 0x76}, [SDL_SCANCODE_F8] = {0x42, 0x77}, [SDL_SCANCODE_F9] = {0x43, 0x78},
    [SDL_SCANCODE_F10] = {0x44, 0x79}, [SDL_SCANCODE_F11] = {0x57, 0x7a}, [SDL_SCANCODE_F12] = {0x58, 0x7b},
    [SDL_SCANCODE_PRINTSCREEN] = {0xb7, 0x2c}, [SDL_SCANCODE_SCROLLLOCK] = {0x46, 0x91},
    [SDL_SCANCODE_PAUSE] = {0xc5, 0x13}, [SDL_SCANCODE_INSERT] = {0xd2, 0x2d}, [SDL_SCANCODE_HOME] = {0xc7, 0x24},
    [SDL_SCANCODE_PAGEUP] = {0xc9, 0x21}, [SDL_SCANCODE_DELETE] = {0xd3, 0x2e}, [SDL_SCANCODE_END] = {0xcf, 0x23},
    [SDL_SCANCODE_PAGEDOWN] = {0xd1, 0x22}, [SDL_SCANCODE_RIGHT] = {0xcd, 0x27}, [SDL_SCANCODE_LEFT] = {0xcb, 0x25},
    [SDL_SCANCODE_DOWN] = {0xd0, 0x28}, [SDL_SCANCODE_UP] = {0xc8, 0x26},
    [SDL_SCANCODE_NUMLOCKCLEAR] = {0x45, 0x90}, [SDL_SCANCODE_KP_DIVIDE] = {0xb5, 0x6f},
    [SDL_SCANCODE_KP_MULTIPLY] = {0x37, 0x6a}, [SDL_SCANCODE_KP_MINUS] = {0x4a, 0x6d},
    [SDL_SCANCODE_KP_PLUS] = {0x4e, 0x6b}, [SDL_SCANCODE_KP_ENTER] = {0x9c, 0x0d},
    [SDL_SCANCODE_KP_1] = {0x4f, 0x61}, [SDL_SCANCODE_KP_2] = {0x50, 0x62}, [SDL_SCANCODE_KP_3] = {0x51, 0x63},
    [SDL_SCANCODE_KP_4] = {0x4b, 0x64}, [SDL_SCANCODE_KP_5] = {0x4c, 0x65}, [SDL_SCANCODE_KP_6] = {0x4d, 0x66},
    [SDL_SCANCODE_KP_7] = {0x47, 0x67}, [SDL_SCANCODE_KP_8] = {0x48, 0x68}, [SDL_SCANCODE_KP_9] = {0x49, 0x69},
    [SDL_SCANCODE_KP_0] = {0x52, 0x60}, [SDL_SCANCODE_KP_PERIOD] = {0x53, 0x6e},
    [SDL_SCANCODE_NONUSBACKSLASH] = {0x56, 0xe2}, [SDL_SCANCODE_APPLICATION] = {0xdd, 0x5d},
    [SDL_SCANCODE_LCTRL] = {0x1d, 0x11}, [SDL_SCANCODE_LSHIFT] = {0x2a, 0x10}, [SDL_SCANCODE_LALT] = {0x38, 0x12},
    [SDL_SCANCODE_LGUI] = {0xdb, 0x5b}, [SDL_SCANCODE_RCTRL] = {0x9d, 0x11}, [SDL_SCANCODE_RSHIFT] = {0x36, 0x10},
    [SDL_SCANCODE_RALT] = {0xb8, 0x12}, [SDL_SCANCODE_RGUI] = {0xdc, 0x5c},
};

static void dispatch(unsigned msg, uintptr_t wp, intptr_t lp)
{
    intptr_t res = 0;
    gmDispatchMsg(s_native, msg, wp, lp, &res);
}

#ifdef _WIN32
/* posted messages SDL does not handle for the game window: WM_INPUT (the game's raw input registrations: SplitInput,
 * MouseCamera, Lua mouse) and the WM_APP range (the intro video's WM_GRAPHNOTIFY; not the registered messages
 * 0xc000 up, e.g. the taskbar's) */
static bool SDLCALL winHook(void *user, MSG *m)
{
    (void)user;
    if (m->hwnd == (HWND)s_native && (m->message == WM_INPUT || (m->message >= WM_APP && m->message < 0xc000))) {
        intptr_t res = 0;
        gmDispatchMsg(s_native, m->message, m->wParam, m->lParam, &res);
    }
    return true;                    /* SDL handles it too (DefWindowProc for WM_INPUT) */
}
#endif

int platSdlCreateWindow(const char *title, int x, int y, int w, int h, int borderless, int iconId)
{
    SDL_PropertiesID p;
    char icon[16];
    snprintf(icon, sizeof(icon), "%d", iconId & 0xffff);
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON, icon);      /* the exe's icon resource, as the Win32 class's */
    SDL_SetHint(SDL_HINT_WINDOWS_INTRESOURCE_ICON_SMALL, icon);
    SDL_SetHint(SDL_HINT_QUIT_ON_LAST_WINDOW_CLOSE, "0");        /* the close request is the game's to handle */
    if (!SDL_Init(SDL_INIT_VIDEO)) {
        logMsg("plat_sdl: SDL_Init(VIDEO) failed: %s", SDL_GetError());
        return 0;
    }
    {
        int v = SDL_GetVersion();
        logMsg("plat_sdl: SDL %d.%d.%d, video driver %s", SDL_VERSIONNUM_MAJOR(v), SDL_VERSIONNUM_MINOR(v),
               SDL_VERSIONNUM_MICRO(v), SDL_GetCurrentVideoDriver());
    }
    p = SDL_CreateProperties();
    SDL_SetStringProperty(p, SDL_PROP_WINDOW_CREATE_TITLE_STRING, title);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_X_NUMBER, x);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_Y_NUMBER, y);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_WIDTH_NUMBER, w);
    SDL_SetNumberProperty(p, SDL_PROP_WINDOW_CREATE_HEIGHT_NUMBER, h);
    SDL_SetBooleanProperty(p, SDL_PROP_WINDOW_CREATE_HIDDEN_BOOLEAN, true);    /* shown at _GM_INIT_SHOW_WND */
    SDL_SetBooleanProperty(p, SDL_PROP_WINDOW_CREATE_BORDERLESS_BOOLEAN, borderless != 0);
    SDL_SetBooleanProperty(p, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, true);
    s_win = SDL_CreateWindowWithProperties(p);
    if (!s_win) {
        logMsg("plat_sdl: no Vulkan window (%s), trying a plain one", SDL_GetError());
        SDL_SetBooleanProperty(p, SDL_PROP_WINDOW_CREATE_VULKAN_BOOLEAN, false);
        s_win = SDL_CreateWindowWithProperties(p);
    }
    SDL_DestroyProperties(p);
    if (!s_win) {
        logMsg("plat_sdl: SDL_CreateWindow failed: %s", SDL_GetError());
        return 0;
    }
    s_winId = SDL_GetWindowID(s_win);
#ifdef _WIN32
    s_native = SDL_GetPointerProperty(SDL_GetWindowProperties(s_win), SDL_PROP_WINDOW_WIN32_HWND_POINTER, NULL);
    SDL_SetWindowsMessageHook(winHook, NULL);
#else
    s_native = s_win;               /* (2026-11-17: no HWND off Windows; the game only needs a non-zero main window
                                     * handle - rhwInitHW 0x46ed90 refuses a zero one, the start failed at step 88 on
                                     * the Steam Deck - so the SDL window itself stands for it) */
#endif
    SDL_StartTextInput(s_win);      /* WM_CHAR (SDL3's text input is off until asked for) */
    logMsg("plat_sdl: window %i x %i at %i, %i%s, native 0x%p", w, h, x, y, borderless ? " borderless" : "", s_native);
    return 1;
}

void platSdlDestroyWindow(void)
{
#ifdef _WIN32
    SDL_SetWindowsMessageHook(NULL, NULL);
#endif
    if (s_win) {
        SDL_StopTextInput(s_win);
        SDL_DestroyWindow(s_win);
    }
    s_win = NULL;
    s_native = NULL;
    SDL_Quit();
}

void *platSdlNativeWindow(void)
{
    return s_native;
}

void *platSdlWindow(void)
{
    return s_win;
}

static int s_ownClose;              /* (Linux diagnostics) the next close request is the game's own */

void platSdlPostClose(void)
{
    SDL_Event e;
    s_ownClose = 1;
    memset(&e, 0, sizeof(e));
    e.type = SDL_EVENT_WINDOW_CLOSE_REQUESTED;
    e.window.windowID = s_winId;
    SDL_PushEvent(&e);
}

void platSdlPlace(int x, int y, int w, int h, int topmost)
{
    if (!s_win)
        return;
    SDL_SetWindowSize(s_win, w, h);
    SDL_SetWindowPosition(s_win, x, y);
    if (topmost) {
        SDL_SetWindowAlwaysOnTop(s_win, true);
        SDL_ShowWindow(s_win);
    }
    SDL_SyncWindow(s_win);
}

static unsigned mouseFlags(void)
{
    SDL_MouseButtonFlags b = SDL_GetMouseState(NULL, NULL);
    SDL_Keymod m = SDL_GetModState();
    unsigned f = 0;
    if (b & SDL_BUTTON_LMASK)
        f |= 0x01;                  /* MK_LBUTTON */
    if (b & SDL_BUTTON_RMASK)
        f |= 0x02;                  /* MK_RBUTTON */
    if (m & SDL_KMOD_SHIFT)
        f |= 0x04;                  /* MK_SHIFT */
    if (m & SDL_KMOD_CTRL)
        f |= 0x08;                  /* MK_CONTROL */
    if (b & SDL_BUTTON_MMASK)
        f |= 0x10;                  /* MK_MBUTTON */
    return f;
}

static intptr_t mousePos(float x, float y)
{
    float d = s_win ? SDL_GetWindowPixelDensity(s_win) : 1.0f;
    int px = (int)(x * (d > 0.0f ? d : 1.0f)), py = (int)(y * (d > 0.0f ? d : 1.0f));
    return (intptr_t)(((unsigned)px & 0xffff) | ((unsigned)py & 0xffff) << 16);
}

static void keyEvent(const SDL_KeyboardEvent *k)
{
    const KEYMAP *m = (unsigned)k->scancode < SDL_SCANCODE_COUNT ? &s_keys[k->scancode] : NULL;
    unsigned vk, msg, alt = (k->mod & SDL_KMOD_ALT) != 0;
    intptr_t lp;
    if (!m || !m->dik)
        return;
    vk = m->vk;
    if (k->key >= 'a' && k->key <= 'z')
        vk = (unsigned)(k->key - 'a' + 'A');        /* the layout's letter, as Windows' virtual keys */
    lp = 1 | (intptr_t)(m->dik & 0x7f) << 16 | (m->dik & 0x80 ? (intptr_t)1 << 24 : 0);
    if (k->down) {
        if (k->repeat)
            lp |= (intptr_t)1 << 30;
        msg = alt || vk == 0x79 || vk == 0x12 ? PLATM_SYSKEYDOWN : PLATM_KEYDOWN;
    } else {
        lp |= (intptr_t)3 << 30;
        msg = alt || vk == 0x79 || vk == 0x12 ? PLATM_SYSKEYUP : PLATM_KEYUP;
    }
    dispatch(msg, vk, lp);
#ifndef _WIN32
    /* (SplitInput: which keyboard; on Windows the game's raw input tells, WM_INPUT through the message hook) */
    inpKeyboardEvent((void *)(uintptr_t)(0x10000u + (unsigned)k->which), m->dik, k->down);
#endif
    if (k->down && msg == PLATM_KEYDOWN && (vk == 0x08 || vk == 0x09 || vk == 0x0d || vk == 0x1b))
        dispatch(PLATM_CHAR, vk, (lp & ~((intptr_t)3 << 30)) | (k->repeat ? (intptr_t)1 << 30 : 0));
}

/* SDL's text (UTF-8) as WM_CHAR bytes of the game language's code page (lang.c langCharFromUnicode: else the
 * system's ANSI code page on Windows; a character neither has is dropped) - as the Win32 build's message pump */
static void textEvent(const char *utf8)
{
    const unsigned char *s = (const unsigned char *)utf8;
    while (*s) {
        unsigned c = *s++;
        int n = c >= 0xf0 ? 3 : c >= 0xe0 ? 2 : c >= 0xc0 ? 1 : 0, b;
        if (c >= 0x80 && !n) {
            continue;               /* (a stray continuation byte) */
        }
        c &= n == 3 ? 0x07u : n == 2 ? 0x0fu : n == 1 ? 0x1fu : 0x7fu;
        while (n-- > 0 && (*s & 0xc0) == 0x80)
            c = c << 6 | (*s++ & 0x3fu);
        if ((b = langCharFromUnicode(c)) >= 0)
            dispatch(PLATM_CHAR, (unsigned)b, 1);
    }
}

static void handle(const SDL_Event *e)
{
    switch (e->type) {
    case SDL_EVENT_QUIT:                    /* a signal / the session's end */
    case SDL_EVENT_WINDOW_CLOSE_REQUESTED:
#ifndef _WIN32
        /* (Linux diagnostics, 2026-11-17: a close in the middle of the intro was seen on the Deck; which kind) */
        logMsg("plat_sdl: %s -> WM_CLOSE", e->type == SDL_EVENT_QUIT
                                              ? "SDL_EVENT_QUIT (a signal such as SIGTERM / SIGINT, or the session's end)"
                                              : s_ownClose ? "the game's own close (platSdlPostClose)"
                                              : "the window's close request (the window manager / compositor)");
        s_ownClose = 0;
#endif
        dispatch(PLATM_CLOSE, 0, 0);
        break;
    case SDL_EVENT_KEY_DOWN:
    case SDL_EVENT_KEY_UP:
        keyEvent(&e->key);
        break;
    case SDL_EVENT_TEXT_INPUT:
        textEvent(e->text.text);
        break;
    case SDL_EVENT_MOUSE_MOTION:
        dispatch(PLATM_MOUSEMOVE, mouseFlags(), mousePos(e->motion.x, e->motion.y));
#ifndef _WIN32
        mouseCamMotion((int)e->motion.xrel, (int)e->motion.yrel);     /* (MouseCamera; Windows: raw input) */
#endif
        break;
    case SDL_EVENT_MOUSE_BUTTON_DOWN:
    case SDL_EVENT_MOUSE_BUTTON_UP: {
        unsigned msg;
        int dbl = e->button.down && e->button.clicks >= 2 && !(e->button.clicks & 1);
        switch (e->button.button) {
        case SDL_BUTTON_LEFT:
            msg = !e->button.down ? PLATM_LBUTTONUP : dbl ? PLATM_LBUTTONDBLCLK : PLATM_LBUTTONDOWN;
            break;
        case SDL_BUTTON_RIGHT:
            msg = !e->button.down ? PLATM_RBUTTONUP : dbl ? PLATM_RBUTTONDBLCLK : PLATM_RBUTTONDOWN;
            break;
        case SDL_BUTTON_MIDDLE:
            msg = e->button.down ? PLATM_MBUTTONDOWN : PLATM_MBUTTONUP;
            break;
        default:
            return;
        }
        dispatch(msg, mouseFlags(), mousePos(e->button.x, e->button.y));
        break;
    }
    case SDL_EVENT_MOUSE_WHEEL: {
        int wx = 0, wy = 0, delta = (int)(e->wheel.y * 120.0f);
        float d = SDL_GetWindowPixelDensity(s_win);
        if (!delta)
            break;
        SDL_GetWindowPosition(s_win, &wx, &wy);                  /* WM_MOUSEWHEEL: the screen position */
        dispatch(PLATM_MOUSEWHEEL, (uintptr_t)(mouseFlags() | ((unsigned)delta & 0xffff) << 16),
                 mousePos(e->wheel.mouse_x + (float)wx / (d > 0.0f ? d : 1.0f),
                          e->wheel.mouse_y + (float)wy / (d > 0.0f ? d : 1.0f)));
        break;
    }
    default:
        break;
    }
}

void platSdlPump(int wait)
{
    SDL_Event e;
    if (wait)
        SDL_WaitEvent(NULL);
    while (SDL_PollEvent(&e))
        handle(&e);
}

void platSdlCursor(int visible)
{
    static int hidden;
    if ((visible == 0) != hidden) {
        hidden = !visible;
        if (hidden)
            SDL_HideCursor();
        else
            SDL_ShowCursor();
    }
}

/* ---- the common part of plat.h ---- */

void platSetTitle(const char *text)
{
#ifdef _WIN32
    wchar_t w[256];
    char u[512];
    if (MultiByteToWideChar(CP_ACP, 0, text, -1, w, 256) &&
        WideCharToMultiByte(CP_UTF8, 0, w, -1, u, sizeof(u), NULL, NULL)) {
        SDL_SetWindowTitle(s_win, u);
        return;
    }
#endif
    SDL_SetWindowTitle(s_win, text);    /* (interim off Windows: the ASCII titles of the game are valid UTF-8) */
}

void platShowWindow(int show)
{
    if (!s_win)
        return;
    if (show)
        SDL_ShowWindow(s_win);
    else
        SDL_HideWindow(s_win);
}

void platWindowToFront(void)
{
    if (s_win)
        SDL_RaiseWindow(s_win);
}

int platIsForeground(void)
{
    return s_win && (SDL_GetWindowFlags(s_win) & SDL_WINDOW_INPUT_FOCUS) != 0;
}

int platClipboardSet(const char *text)
{
    return SDL_SetClipboardText(text);
}

int platOpenUrl(const char *url)
{
    return SDL_OpenURL(url);
}

intptr_t platSendToGame(unsigned msg, uintptr_t wp, intptr_t lp)
{
#ifdef _WIN32
    return (intptr_t)SendMessageA((HWND)s_native, msg, (WPARAM)wp, (LPARAM)lp);    /* (through SDL's procedure) */
#else
    intptr_t res = 0;
    gmDispatchMsg(s_native, msg, wp, lp, &res);
    return res;
#endif
}

void platPostCharToGame(unsigned cp)
{
    char u[5] = {0};
    if (cp < 0x80)
        u[0] = (char)cp;
    else if (cp < 0x800)
        u[0] = (char)(0xc0 | cp >> 6), u[1] = (char)(0x80 | (cp & 0x3f));
    else if (cp < 0x10000)
        u[0] = (char)(0xe0 | cp >> 12), u[1] = (char)(0x80 | (cp >> 6 & 0x3f)), u[2] = (char)(0x80 | (cp & 0x3f));
    else
        return;
    textEvent(u);                   /* (SDL's text input path) */
}

unsigned platScanToVk(unsigned scan)
{
#ifdef _WIN32
    return MapVirtualKeyA(scan, 1 /* MAPVK_VSC_TO_VK */);
#else
    int i;
    for (i = 0; i < SDL_SCANCODE_COUNT; i++)
        if (s_keys[i].dik && s_keys[i].dik == scan)
            return s_keys[i].vk;
    return 0;
#endif
}

unsigned platVkToScan(unsigned vk)
{
#ifdef _WIN32
    return MapVirtualKeyA(vk, 4 /* MAPVK_VK_TO_VSC_EX */);
#else
    int i;
    for (i = 0; i < SDL_SCANCODE_COUNT; i++)
        if (s_keys[i].dik && s_keys[i].vk == vk)
            return s_keys[i].dik & 0x80 ? 0xe000u | (s_keys[i].dik & 0x7fu) : s_keys[i].dik;
    return 0;
#endif
}

int platCursorPos(int *x, int *y)
{
#ifdef _WIN32
    POINT pt;
    GetCursorPos(&pt);
    ScreenToClient((HWND)s_native, &pt);
    *x = pt.x;
    *y = pt.y;
#else
    float fx = 0.0f, fy = 0.0f, d = s_win ? SDL_GetWindowPixelDensity(s_win) : 1.0f;
    SDL_GetMouseState(&fx, &fy);    /* (relative to the focused window) */
    *x = (int)(fx * (d > 0.0f ? d : 1.0f));
    *y = (int)(fy * (d > 0.0f ? d : 1.0f));
#endif
    return 1;
}

int platAppInBackground(void)
{
#ifdef _WIN32
    HWND fg = GetForegroundWindow();    /* (as the Win32 build: a window of our own, e.g. -dev's console, counts) */
    DWORD fgPid = 0;
    if (fg)
        GetWindowThreadProcessId(fg, &fgPid);
    return fg && fgPid != GetCurrentProcessId();
#else
    return SDL_GetKeyboardFocus() == NULL;  /* (no window of the game has the keyboard) */
#endif
}

int platModHeld(int which)
{
    SDL_Keymod m = SDL_GetModState();
    return (m & (which == 0 ? SDL_KMOD_SHIFT : which == 1 ? SDL_KMOD_CTRL : SDL_KMOD_ALT)) != 0;
}

unsigned platTicksMs(void)
{
    return (unsigned)SDL_GetTicks();
}

int64_t platCounter(void)
{
    return (int64_t)SDL_GetPerformanceCounter();
}

int64_t platCounterFreq(void)
{
    return (int64_t)SDL_GetPerformanceFrequency();
}

void platErrorBox(const char *title, const char *text)
{
    SDL_ShowSimpleMessageBox(SDL_MESSAGEBOX_ERROR, title, text, NULL);
}

int platKeyDown(unsigned vk)
{
#ifdef _WIN32
    return (GetAsyncKeyState((int)vk) & 0x8000) != 0;
#else
    int i, n = 0;
    const bool *st = SDL_GetKeyboardState(&n);
    if (vk == 1 || vk == 2 || vk == 4) {    /* VK_LBUTTON / VK_RBUTTON / VK_MBUTTON */
        SDL_MouseButtonFlags b = SDL_GetMouseState(NULL, NULL);
        return (b & (vk == 1 ? SDL_BUTTON_LMASK : vk == 2 ? SDL_BUTTON_RMASK : SDL_BUTTON_MMASK)) != 0;
    }
    for (i = 0; i < SDL_SCANCODE_COUNT && i < n; i++)
        if (s_keys[i].dik && s_keys[i].vk == vk && st[i])
            return 1;
    return 0;
#endif
}

void platCaptureMouse(int on)
{
#ifdef _WIN32
    if (on)
        SetCapture((HWND)s_native);
    else
        ReleaseCapture();
#else
    SDL_CaptureMouse(on != 0);
#endif
}

void platRelativeMouse(int on)
{
    if (s_win)
        SDL_SetWindowRelativeMouseMode(s_win, on != 0);
}

int platAppInForeground(void)
{
#ifdef _WIN32
    DWORD pid = 0;
    HWND f = GetForegroundWindow();
    if (!f)
        return 0;
    GetWindowThreadProcessId(f, &pid);
    return pid == GetCurrentProcessId();
#else
    return SDL_GetKeyboardFocus() != NULL;
#endif
}

void platPostClose(void)
{
    platSdlPostClose();
}

const char *platKeyName(unsigned dik)
{
    int i;
    for (i = 0; i < SDL_SCANCODE_COUNT; i++)
        if (s_keys[i].dik && s_keys[i].dik == dik)
            return SDL_GetScancodeName((SDL_Scancode)i);
    return "";
}
