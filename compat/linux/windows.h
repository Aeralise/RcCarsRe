/* compat\linux\windows.h - the Win32 subset the rebuild's portable code needs, for the Linux build only (new code,
 * not in the original; 2026-11-17, phase 2 of the Linux / Steam Deck plan, _re\research\reimpl\linux.md). It is on
 * the include path of the Linux toolchain only (tools\linux_probe.py: zig cc -target x86_64-linux-gnu); the Windows
 * builds use the SDK's windows.h.
 *
 * What is here: the Win32 base types and structures the engine's own data uses (DWORD, RECT, POINT, MSG, HWND as an
 * opaque pointer ...), calling-convention and MSVC CRT spellings (__cdecl, _stricmp, _snprintf, __int64 ...), the
 * kernel32 string helpers (lstrcpynA ...) as inline C, and the message / virtual-key numbers the window procedure
 * reads (winuser.h values). What is NOT here on purpose: any Win32 function with system behaviour (files, registry,
 * ini files, windows, threads, COM, DirectX ...). A source that still calls one fails to compile on Linux - that list
 * is the port's work list (linux.md), each to be replaced by the platform layer (include\plat.h) or a portable
 * module, not by an emulation here. */
#ifndef RCRE_COMPAT_WINDOWS_H
#define RCRE_COMPAT_WINDOWS_H

#include "msvc.h"             /* calling conventions, __int64, the CRT spellings */

/* ---- base types (LP64: long is 64-bit on Linux, so LONG / DWORD are int-sized here) ---- */
typedef int BOOL;
typedef unsigned char BYTE, BOOLEAN, UCHAR;
typedef unsigned short WORD, USHORT;
typedef unsigned int DWORD, UINT, ULONG;
typedef int INT, LONG;
typedef short SHORT;
typedef char CHAR;
typedef uint16_t WCHAR;
typedef float FLOAT;
typedef long long LONGLONG;
typedef unsigned long long ULONGLONG, DWORD64, UINT64;
typedef long long INT64;
typedef intptr_t INT_PTR, LONG_PTR, LPARAM, LRESULT;
typedef uintptr_t UINT_PTR, ULONG_PTR, DWORD_PTR, WPARAM, SIZE_T;
typedef void *PVOID, *LPVOID, *HANDLE;
typedef const void *LPCVOID;
typedef char *LPSTR, *PSTR;
typedef const char *LPCSTR, *PCSTR;
typedef BYTE *LPBYTE;
typedef DWORD *LPDWORD;
typedef LONG HRESULT;
typedef struct HWND__ *HWND;
typedef struct HINSTANCE__ *HINSTANCE, *HMODULE;
typedef struct HDC__ *HDC;
typedef struct HICON__ *HICON, *HCURSOR;
typedef struct HBRUSH__ *HBRUSH;
typedef struct HFONT__ *HFONT;
typedef struct HKEY__ *HKEY;
typedef DWORD COLORREF;

typedef union LARGE_INTEGER {
    struct {
        DWORD LowPart;
        LONG HighPart;
    };
    struct {
        DWORD LowPart;
        LONG HighPart;
    } u;
    LONGLONG QuadPart;
} LARGE_INTEGER;

typedef struct RECT {
    LONG left, top, right, bottom;
} RECT, *LPRECT;
typedef const RECT *LPCRECT;
typedef struct POINT {
    LONG x, y;
} POINT, *LPPOINT;
typedef struct SIZE {
    LONG cx, cy;
} SIZE;
typedef struct MSG {
    HWND hwnd;
    UINT message;
    WPARAM wParam;
    LPARAM lParam;
    DWORD time;
    POINT pt;
} MSG;
typedef struct GUID {
    DWORD Data1;
    WORD Data2, Data3;
    BYTE Data4[8];
} GUID;
typedef struct LUID {
    DWORD LowPart;
    LONG HighPart;
} LUID;
typedef struct SYSTEMTIME {         /* (filled by platLocalTime, include\plat.h PLATTIME has the same layout) */
    WORD wYear, wMonth, wDayOfWeek, wDay, wHour, wMinute, wSecond, wMilliseconds;
} SYSTEMTIME;
#pragma pack(push, 2)
typedef struct BITMAPFILEHEADER {   /* (the frame dumps' / screenshots' BMP files) */
    WORD bfType;
    DWORD bfSize;
    WORD bfReserved1, bfReserved2;
    DWORD bfOffBits;
} BITMAPFILEHEADER;
#pragma pack(pop)
typedef struct BITMAPINFOHEADER {
    DWORD biSize;
    LONG biWidth, biHeight;
    WORD biPlanes, biBitCount;
    DWORD biCompression, biSizeImage;
    LONG biXPelsPerMeter, biYPelsPerMeter;
    DWORD biClrUsed, biClrImportant;
} BITMAPINFOHEADER;
#define BI_RGB 0
typedef struct FILETIME {
    DWORD dwLowDateTime, dwHighDateTime;
} FILETIME;

#define TRUE 1
#define FALSE 0
#define MAX_PATH 260
#define S_OK ((HRESULT)0)
#define SUCCEEDED(hr) ((HRESULT)(hr) >= 0)
#define FAILED(hr) ((HRESULT)(hr) < 0)
#define INVALID_HANDLE_VALUE ((HANDLE)(intptr_t)-1)

/* ---- macros ---- */
#define LOWORD(l) ((WORD)((DWORD_PTR)(l) & 0xffff))
#define HIWORD(l) ((WORD)(((DWORD_PTR)(l) >> 16) & 0xffff))
#define LOBYTE(w) ((BYTE)((DWORD_PTR)(w) & 0xff))
#define HIBYTE(w) ((BYTE)(((DWORD_PTR)(w) >> 8) & 0xff))
#define MAKEWORD(a, b) ((WORD)(((BYTE)(a)) | ((WORD)((BYTE)(b))) << 8))
#define MAKELONG(a, b) ((LONG)(((WORD)(a)) | ((DWORD)((WORD)(b))) << 16))
#define RGB(r, g, b) ((COLORREF)(((BYTE)(r) | ((WORD)((BYTE)(g)) << 8)) | (((DWORD)(BYTE)(b)) << 16)))
#define ZeroMemory(p, n) memset((p), 0, (n))
#define CopyMemory(d, s, n) memcpy((d), (s), (n))
#define FillMemory(p, n, v) memset((p), (v), (n))
#define UNREFERENCED_PARAMETER(p) (void)(p)
#define MAKEINTRESOURCEA(i) ((LPSTR)(ULONG_PTR)(WORD)(i))
#define YieldProcessor() __builtin_ia32_pause()

/* ---- kernel32's string helpers (pure functions) ---- */
static inline char *lstrcpyA(char *d, const char *s)
{
    return strcpy(d, s);
}
static inline char *lstrcatA(char *d, const char *s)
{
    return strcat(d, s);
}
static inline int lstrlenA(const char *s)
{
    return s ? (int)strlen(s) : 0;
}
static inline int lstrcmpA(const char *a, const char *b)
{
    return strcmp(a, b);
}
static inline int lstrcmpiA(const char *a, const char *b)
{
    return strcasecmp(a, b);
}
static inline char *lstrcpynA(char *d, const char *s, int n)
{
    int i;
    if (n <= 0)
        return d;
    for (i = 0; i < n - 1 && s[i]; i++)
        d[i] = s[i];
    d[i] = 0;
    return d;
}
#define wsprintfA sprintf           /* (user32's formatter; the game's formats are plain C ones) */

/* the atomic primitives (compiler built-ins) */
static inline LONG InterlockedExchange(volatile LONG *p, LONG v)
{
    return __atomic_exchange_n(p, v, __ATOMIC_SEQ_CST);
}
static inline LONG InterlockedExchangeAdd(volatile LONG *p, LONG v)
{
    return __atomic_fetch_add(p, v, __ATOMIC_SEQ_CST);
}
#define SecureZeroMemory(p, n) memset((p), 0, (n))
#define VK_OEM_PLUS 0xbb
#define VK_OEM_MINUS 0xbd
#define VK_OEM_COMMA 0xbc
#define VK_OEM_PERIOD 0xbe
#define VK_LBUTTON 0x01
#define VK_RBUTTON 0x02
#define VK_MBUTTON 0x04

static inline int MulDiv(int a, int b, int c)
{
    long long r;
    if (!c)
        return -1;
    r = (long long)a * b;
    r = (r >= 0) == (c > 0) ? (r + (c > 0 ? c : -c) / 2) / c : (r - (c > 0 ? c : -c) / 2) / c;
    return (int)r;
}

/* ---- winuser.h numbers the window procedure reads (include\plat.h has the same as PLATM_*) ---- */
#define WM_CLOSE 0x0010
#define WM_SETCURSOR 0x0020
#define WM_COMPACTING 0x0041
#define WM_INPUT 0x00ff
#define WM_KEYDOWN 0x0100
#define WM_KEYUP 0x0101
#define WM_CHAR 0x0102
#define WM_SYSKEYDOWN 0x0104
#define WM_SYSKEYUP 0x0105
#define WM_MOUSEMOVE 0x0200
#define WM_LBUTTONDOWN 0x0201
#define WM_LBUTTONUP 0x0202
#define WM_LBUTTONDBLCLK 0x0203
#define WM_RBUTTONDOWN 0x0204
#define WM_RBUTTONUP 0x0205
#define WM_RBUTTONDBLCLK 0x0206
#define WM_MBUTTONDOWN 0x0207
#define WM_MBUTTONUP 0x0208
#define WM_MOUSEWHEEL 0x020a
#define WM_DEVICECHANGE 0x0219
#define WM_APP 0x8000
#define HTCLIENT 1

#define VK_BACK 0x08
#define VK_TAB 0x09
#define VK_RETURN 0x0d
#define VK_SHIFT 0x10
#define VK_CONTROL 0x11
#define VK_MENU 0x12
#define VK_PAUSE 0x13
#define VK_CAPITAL 0x14
#define VK_ESCAPE 0x1b
#define VK_SPACE 0x20
#define VK_PRIOR 0x21
#define VK_NEXT 0x22
#define VK_END 0x23
#define VK_HOME 0x24
#define VK_LEFT 0x25
#define VK_UP 0x26
#define VK_RIGHT 0x27
#define VK_DOWN 0x28
#define VK_SNAPSHOT 0x2c
#define VK_INSERT 0x2d
#define VK_DELETE 0x2e
#define VK_LWIN 0x5b
#define VK_RWIN 0x5c
#define VK_APPS 0x5d
#define VK_NUMPAD0 0x60
#define VK_MULTIPLY 0x6a
#define VK_ADD 0x6b
#define VK_SUBTRACT 0x6d
#define VK_DECIMAL 0x6e
#define VK_DIVIDE 0x6f
#define VK_F1 0x70
#define VK_F2 0x71
#define VK_F3 0x72
#define VK_F4 0x73
#define VK_F5 0x74
#define VK_F6 0x75
#define VK_F7 0x76
#define VK_F8 0x77
#define VK_F9 0x78
#define VK_F10 0x79
#define VK_F11 0x7a
#define VK_F12 0x7b
#define VK_NUMLOCK 0x90
#define VK_SCROLL 0x91
#define VK_LSHIFT 0xa0
#define VK_RSHIFT 0xa1
#define VK_LCONTROL 0xa2
#define VK_RCONTROL 0xa3
#define VK_LMENU 0xa4
#define VK_RMENU 0xa5

#define MB_OK 0x0
#define MB_ICONHAND 0x10
#define MB_ICONERROR 0x10

#endif
