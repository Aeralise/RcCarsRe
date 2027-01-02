/* The platform layer on Win32 (new code, not in the original; 2026-11-17; include\plat.h). Each function is the
 * Win32 call the engine made in place before the layer existed, on the game's window g_hWnd, so the default build
 * behaves exactly as before. The window's creation, its procedure and the message loop stay in gmwin.c (0x48ba40,
 * 0x48c0c0, 0x48bc10). */
#include "gm.h"
#include <mmsystem.h>
#include <shellapi.h>
#include "plat.h"

void platSetTitle(const char *text)
{
    SetWindowTextA(g_hWnd, text);
}

void platShowWindow(int show)
{
    if (show) {
        ShowWindow(g_hWnd, SW_SHOW);
        UpdateWindow(g_hWnd);
    } else
        ShowWindow(g_hWnd, SW_HIDE);
}

void platWindowToFront(void)
{
    SetForegroundWindow(g_hWnd);
}

int platIsForeground(void)
{
    return GetForegroundWindow() == g_hWnd;
}

int platClipboardSet(const char *text)
{
    size_t n = strlen(text) + 1;
    HGLOBAL h;
    int ok = 0;
    if (!OpenClipboard(g_hWnd))
        return 0;
    if ((h = GlobalAlloc(GMEM_MOVEABLE, n)) != NULL) {
        memcpy(GlobalLock(h), text, n);
        GlobalUnlock(h);
        EmptyClipboard();
        if (!(ok = SetClipboardData(CF_TEXT, h) != NULL))
            GlobalFree(h);
    }
    CloseClipboard();
    return ok;
}

int platOpenUrl(const char *url)
{
    return (INT_PTR)ShellExecuteA(g_hWnd, "open", url, NULL, NULL, SW_SHOWNORMAL) > 32;
}

intptr_t platSendToGame(unsigned msg, uintptr_t wp, intptr_t lp)
{
    return (intptr_t)SendMessageA(g_hWnd, msg, (WPARAM)wp, (LPARAM)lp);
}

void platPostCharToGame(unsigned cp)
{
    if (g_hWnd && cp < 0x10000)
        PostMessageW(g_hWnd, WM_CHAR, (WPARAM)cp, 1);
}

unsigned platScanToVk(unsigned scan)
{
    return MapVirtualKeyA(scan, 1 /* MAPVK_VSC_TO_VK */);
}

unsigned platVkToScan(unsigned vk)
{
    return MapVirtualKeyA(vk, 4 /* MAPVK_VK_TO_VSC_EX */);
}

int platCursorPos(int *x, int *y)
{
    POINT pt;
    GetCursorPos(&pt);
    ScreenToClient(g_hWnd, &pt);
    *x = pt.x;
    *y = pt.y;
    return 1;
}

int platAppInBackground(void)
{
    HWND fg = GetForegroundWindow();
    DWORD fgPid = 0;
    if (fg)
        GetWindowThreadProcessId(fg, &fgPid);
    return fg && fgPid != GetCurrentProcessId();
}

int platModHeld(int which)
{
    int vk = which == 0 ? VK_SHIFT : which == 1 ? VK_CONTROL : VK_MENU;
    return (GetAsyncKeyState(vk) & 0x8000) != 0;
}

unsigned platTicksMs(void)
{
    return timeGetTime();
}

int64_t platCounter(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return c.QuadPart;
}

int64_t platCounterFreq(void)
{
    LARGE_INTEGER f;
    QueryPerformanceFrequency(&f);
    return f.QuadPart;
}

void platErrorBox(const char *title, const char *text)
{
    MessageBoxA(NULL, text, title, MB_OK | MB_ICONERROR);
}

int platKeyDown(unsigned vk)
{
    return (GetAsyncKeyState((int)vk) & 0x8000) != 0;
}

void platCaptureMouse(int on)
{
    if (on)
        SetCapture(g_hWnd);
    else
        ReleaseCapture();
}

int platAppInForeground(void)
{
    DWORD pid = 0;
    HWND f = GetForegroundWindow();
    if (!f)
        return 0;
    GetWindowThreadProcessId(f, &pid);
    return pid == GetCurrentProcessId();
}

void platPostClose(void)
{
    PostMessageA(g_hWnd, WM_CLOSE, 0, 0);
}
