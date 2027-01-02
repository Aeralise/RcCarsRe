/* The platform layer (new code, not in the original; 2026-11-17, phase 2 of the Linux / Steam Deck plan,
 * _re\research\reimpl\linux.md). The game's window, its event loop, the keyboard / mouse events, the clock, the
 * error box and the Vulkan surface go through these functions, so that one build can run on Win32 (the default,
 * src\plat\plat_win32.c, behaviour unchanged) and one on SDL3 (src\plat\plat_sdl.c, build_game_sdl.bat,
 * RCRE_PLAT_SDL defined; the Vulkan surface in src\render\vksdl.c).
 *
 * The engine itself is a window-procedure consumer (0x48c0c0): its input arrives as WM_KEYDOWN / WM_CHAR /
 * WM_MOUSEMOVE ... with the Win32 lParam layout (the scan code in bits 16..23, the extended flag in bit 24, the
 * repeat flag in bit 30). The SDL build keeps that contract: plat_sdl.c turns SDL's events into the same messages
 * and hands them to gmDispatchMsg (gmwin.c), the window procedure's game half. The message numbers are given here
 * (PLATM_*) so that plat_sdl.c does not need windows.h. */
#ifndef PLAT_H
#define PLAT_H

#include <stdint.h>
#include <stdio.h>

/* the Win32 message numbers the engine's window procedure reads (winuser.h values) */
#define PLATM_CLOSE         0x0010
#define PLATM_KEYDOWN       0x0100
#define PLATM_KEYUP         0x0101
#define PLATM_CHAR          0x0102
#define PLATM_SYSKEYDOWN    0x0104
#define PLATM_SYSKEYUP      0x0105
#define PLATM_MOUSEMOVE     0x0200
#define PLATM_LBUTTONDOWN   0x0201
#define PLATM_LBUTTONUP     0x0202
#define PLATM_LBUTTONDBLCLK 0x0203
#define PLATM_RBUTTONDOWN   0x0204
#define PLATM_RBUTTONUP     0x0205
#define PLATM_RBUTTONDBLCLK 0x0206
#define PLATM_MBUTTONDOWN   0x0207
#define PLATM_MBUTTONUP     0x0208
#define PLATM_MOUSEWHEEL    0x020a

/* gmwin.c: the window procedure's game half (0x48c0c0 without DefWindowProc); returns 1 when the message was
 * taken (the Win32 procedure then returns *res instead of calling DefWindowProc) */
int gmDispatchMsg(void *hwnd, unsigned msg, uintptr_t wp, intptr_t lp, intptr_t *res);
/* gminput.c: a key of one keyboard (SplitInput: Win32 raw input; Linux: SDL's keyboard ids, from plat_sdl.c) */
void inpKeyboardEvent(void *dev, unsigned dik, int down);
/* padcam.c: MouseCamera's relative mouse motion (Linux: SDL's relative mouse mode, from plat_sdl.c) */
void mouseCamMotion(int dx, int dy);

/* ---- the window (Win32: g_hWnd) ---- */
void platSetTitle(const char *text);    /* SetWindowTextA (the game's text, the system code page) */
void platShowWindow(int show);          /* 1: ShowWindow(SW_SHOW) + UpdateWindow; 0: ShowWindow(SW_HIDE) */
void platWindowToFront(void);           /* SetForegroundWindow */
int platIsForeground(void);             /* the game window has the keyboard focus (GetForegroundWindow() == g_hWnd) */
int platClipboardSet(const char *text); /* plain ASCII text onto the clipboard; 1 done */
int platOpenUrl(const char *url);       /* a page of ours in the player's browser; 1 done */
int platModHeld(int which);             /* 0 Shift, 1 Ctrl, 2 Alt held on the keyboard now (GetAsyncKeyState) */
int platAppInForeground(void);          /* the foreground window is one of this process's (luafx.c) */
int platAppInBackground(void);          /* the foreground window belongs to another process (snd.c BackgroundSound) */
/* (test aids) a window message to the game's own window: SendMessageA(g_hWnd) on Windows (in the SDL build through
 * SDL's window procedure), gmDispatchMsg on Linux; scan code <-> virtual key (MapVirtualKeyA VSC_TO_VK /
 * VK_TO_VSC_EX; the SDL build's own table off Windows) */
intptr_t platSendToGame(unsigned msg, uintptr_t wp, intptr_t lp);
/* (test aids) a typed character (Unicode code point) the way a key's character comes: PostMessageW(g_hWnd, WM_CHAR)
 * through the message loop (gmwin.c pumpMessages) on Windows, SDL's text input path in the SDL build */
void platPostCharToGame(unsigned cp);
void platPostClose(void);               /* PostMessageA(g_hWnd, WM_CLOSE, 0, 0): the close through the loop */
unsigned platScanToVk(unsigned scan);
const char *platKeyName(unsigned dik);  /* (SDL build) a key's name by its DirectInput code ("" unknown) */
unsigned platVkToScan(unsigned vk);
int platKeyDown(unsigned vk);           /* a virtual key held now (GetAsyncKeyState & 0x8000) */
void platCaptureMouse(int on);          /* SetCapture(g_hWnd) / ReleaseCapture */
int platCursorPos(int *x, int *y);      /* the mouse in the window's client pixels (GetCursorPos + ScreenToClient) */

/* ---- the clock ---- */
unsigned platTicksMs(void);             /* milliseconds (timeGetTime) */
int64_t platCounter(void);              /* a monotonic high-resolution counter (QueryPerformanceCounter) */
int64_t platCounterFreq(void);          /* its ticks per second */

/* ---- messages ---- */
void platErrorBox(const char *title, const char *text);     /* MessageBoxA(NULL, MB_OK | MB_ICONERROR) */

/* ---- files, paths, time, environment, threads (src\plat\platsys_win32.c: the Win32 calls they replace, so the
 * Windows builds behave as before; src\plat\platsys_posix.c: Linux). The game's paths keep their backslashes
 * inside the game; the Linux side turns them into '/' and finds each part of a path case-insensitively (the
 * game's data is mixed case and ext4 is case-sensitive), and the exe's path comes back with backslashes. */
#define PLAT_ATTR_NONE 0xffffffffu      /* INVALID_FILE_ATTRIBUTES */
#define PLAT_ATTR_DIR 0x10u             /* FILE_ATTRIBUTE_DIRECTORY */
#define PLAT_FIND_NONE ((void *)(intptr_t)-1)   /* INVALID_HANDLE_VALUE of FindFirstFileA */

typedef struct PLATFILETIME {
    uint32_t dwLowDateTime, dwHighDateTime;     /* 100 ns since 1601 (FILETIME) */
} PLATFILETIME;

typedef struct PLATFINDDATA {           /* the WIN32_FIND_DATAA fields the game reads, same names */
    uint32_t dwFileAttributes;
    PLATFILETIME ftLastWriteTime;
    uint32_t nFileSizeLow;
    char cFileName[260];
} PLATFINDDATA;

typedef struct PLATTIME {               /* SYSTEMTIME's fields, same names */
    uint16_t wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} PLATTIME;

unsigned platFileAttr(const char *path);                /* GetFileAttributesA */
void *platFindFirst(const char *mask, PLATFINDDATA *fd);    /* FindFirstFileA: PLAT_FIND_NONE when nothing */
int platFindNext(void *h, PLATFINDDATA *fd);            /* FindNextFileA */
void platFindClose(void *h);                            /* FindClose */
int platCopyFile(const char *from, const char *to, int failIfExists);   /* CopyFileA: 1 = ok */
int platDeleteFile(const char *path);                   /* DeleteFileA */
int platMoveReplace(const char *from, const char *to);  /* MoveFileExA(MOVEFILE_REPLACE_EXISTING) */
int platMkdir(const char *path);                        /* CreateDirectoryA(path, NULL) */
int platRmdir(const char *path);                        /* RemoveDirectoryA */
unsigned platFullPath(const char *path, char *out, unsigned size);  /* GetFullPathNameA (0: failed) */
unsigned platExePath(char *out, unsigned size);         /* GetModuleFileNameA(NULL, ...) */
FILE *platFopen(const char *path, const char *mode);    /* fopen (Linux: the case-insensitive path) */
int platAccess(const char *path, int mode);             /* _access */
unsigned platTickCount(void);                           /* GetTickCount */
void platLocalTime(PLATTIME *t);                        /* GetLocalTime */
unsigned platGetEnv(const char *name, char *out, unsigned size);    /* GetEnvironmentVariableA */
void *platMutexCreate(void);                            /* a CRITICAL_SECTION */
void platMutexLock(void *m);
void platMutexUnlock(void *m);
void platMutexDestroy(void *m);
void *platThreadCreate(unsigned (*fn)(void *), void *arg);  /* CreateThread (the handle: platThreadJoin) */
void platThreadJoin(void *t);                           /* WaitForSingleObject(INFINITE) + CloseHandle */
void platSleep(unsigned ms);                            /* Sleep */
/* (2026-12-03, the parallel texture decoding, src\modern\texpar.c) */
void *platCondCreate(void);                             /* a CONDITION_VARIABLE (used with a platMutex) */
void platCondWait(void *c, void *m);                    /* SleepConditionVariableCS(INFINITE): m locked once */
void platCondWakeAll(void *c);                          /* WakeAllConditionVariable */
void platCondDestroy(void *c);
int platCpuCount(void);                                 /* the logical processors (every processor group) */
unsigned long long platMemAvail(void);                  /* the free physical memory in bytes, 0 unknown */

/* ---- ini files (src\plat\platini.c, every build: our own, with Windows' rules) ---- */
size_t platIniComment(const char *s, size_t n);          /* the value's length before a "  ; comment" */
unsigned platIniGetString(const char *sec, const char *key, const char *def, char *out, unsigned size,
                          const char *path);            /* GetPrivateProfileStringA */
unsigned platIniGetInt(const char *sec, const char *key, int def, const char *path);    /* GetPrivateProfileIntA */
int platIniWrite(const char *sec, const char *key, const char *value, const char *path);  /* WritePrivateProfileStringA
                                                                                           * (NULL value: delete) */
void platDebugString(const char *s);                    /* OutputDebugStringA (Linux: nothing) */
unsigned platLastError(void);                           /* GetLastError (Linux: errno) */
void platMonitorRect(int *left, int *top, int *right, int *bottom); /* the primary monitor (GetMonitorInfoA) */
int platWindowDpi(void *hwnd);          /* the window's monitor DPI, 96 = 100 % (GetDpiForWindow / LOGPIXELSX) */
int platDisplayMode(int index, int *w, int *h, int *bpp, int *hz);  /* EnumDisplaySettingsA (-1: the desktop's);
                                                                     * 0 = no such mode */
unsigned platGetCwd(char *out, unsigned size);          /* GetCurrentDirectoryA */
int platSetCwd(const char *dir);                        /* SetCurrentDirectoryA */
int platSha256(const void *data, unsigned size, unsigned char out[32]);   /* BCrypt SHA-256 (Linux: sha256.c) */
void platRandom(void *out, unsigned size);              /* BCryptGenRandom (Linux: getrandom) */
int platPhysicalMacs(unsigned char macs[][6], int max); /* the physical network adapters' MACs, sorted */
unsigned platSystemVolumeSerial(void);                  /* the system drive's serial (Linux: 0) */
int platMachineGuid(char *out, int size);               /* MachineGuid (Linux: /etc/machine-id) */
const unsigned char *platResource(int id, unsigned *size);    /* an RCDATA resource of res\rccars.rc */
void platErrorBoxGame(const char *text);    /* MessageBoxA(g_hWnd, text, NULL, MB_ICONHAND) */
unsigned platTempDir(char *out, unsigned size);         /* GetTempPathA (ends with a backslash) */
unsigned platProcessId(void);                           /* GetCurrentProcessId */
/* the game's code pages (1250 / 1251 / 1252) and UTF-8 (Linux: iconv of glibc); each > 0 when converted */
int platUtf8ToCp(unsigned cp, const char *utf8, char *out, int size);  /* MB_ERR_INVALID_CHARS, unmapped -> '?' */
int platCpToUtf8(unsigned cp, const char *in, char *out, int size);

/* ---- diagnostics (new, 2026-11-17, after the first Steam Deck run; _re\research\reimpl\linux.md 11) ----
 * PLAT_STAGE: a breadcrumb, a pointer store of a string literal (every build; defined in platsys_win32.c /
 * platsys_posix.c). Only the Linux build reads it: its crash handler and stall watchdog (src\plat\crash_posix.c)
 * log the last stage the game reached. */
extern const char *volatile g_platStage;
#define PLAT_STAGE(s) (g_platStage = (s))
#ifndef _WIN32
void platCrashInstall(void);            /* the fatal-signal handlers (backtrace into game_dbg.log) */
void platWatchStart(void);              /* the stall watchdog thread (after the log is open) */
void platWatchTick(void);               /* the main loop made progress (once a loop iteration) */
void platWatchIdle(int idle);           /* 1: the main loop waits on purpose (suspended window), no stall */
#endif

#ifdef RCRE_PLAT_SDL
/* ---- the SDL3 build's window and event loop (plat_sdl.c) ---- */
int platSdlCreateWindow(const char *title, int x, int y, int w, int h, int borderless, int iconId);
void platSdlDestroyWindow(void);
void *platSdlNativeWindow(void);        /* the HWND on Windows (for the Win32-only modules), else NULL */
void *platSdlWindow(void);              /* the SDL_Window */
void platSdlPump(int wait);             /* 1: wait for an event first (WaitMessage) */
void platSdlPostClose(void);            /* PostMessage(WM_CLOSE): the close arrives through the next pump */
void platSdlPlace(int x, int y, int w, int h, int topmost);     /* the client area's position and size */
void platSdlCursor(int visible);        /* the mouse cursor over the window (WM_SETCURSOR's SetCursor(NULL)) */
void platRelativeMouse(int on);         /* (Linux MouseCamera) SDL's relative mouse mode on the window */
#endif

#endif
