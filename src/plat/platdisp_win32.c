/* The platform layer's display and message box functions on Windows (new code, not in the original; 2026-11-17;
 * include\plat.h), apart from platsys_win32.c so that the 32-bit test harness (build.bat) does not need user32 /
 * gdi32. Each is the Win32 code it replaced, unchanged. */
#include <winsock2.h>
#include <windows.h>
#include <iphlpapi.h>
#include <bcrypt.h>
#include <stdlib.h>
#pragma comment(lib, "iphlpapi.lib")     /* (the network ids, moved here from netinst.c) */
#pragma comment(lib, "bcrypt.lib")
#include <string.h>
#include "plat.h"

/* (the code of modern.c's modernMonitorRect, moved here unchanged) */
void platMonitorRect(int *left, int *top, int *right, int *bottom)
{
    MONITORINFO mi;
    POINT origin = {0, 0};
    mi.cbSize = sizeof(mi);
    if (GetMonitorInfoA(MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY), &mi)) {
        *left = mi.rcMonitor.left, *top = mi.rcMonitor.top;
        *right = mi.rcMonitor.right, *bottom = mi.rcMonitor.bottom;
        return;
    }
    *left = *top = 0;
    *right = GetSystemMetrics(SM_CXSCREEN);
    *bottom = GetSystemMetrics(SM_CYSCREEN);
}

/* (modern.c's windowDpi, moved here unchanged) GetDpiForWindow exists from Windows 10 1607 */
int platWindowDpi(void *hwnd)
{
    typedef UINT (WINAPI *GETDPIFORWINDOW)(HWND);
    static GETDPIFORWINDOW getDpi;
    static int looked;
    int dpi = 96;
    if (!looked) {
        looked = 1;
        getDpi = (GETDPIFORWINDOW)GetProcAddress(GetModuleHandleA("user32.dll"), "GetDpiForWindow");
    }
    if (getDpi && hwnd)
        dpi = (int)getDpi((HWND)hwnd);
    else {
        HDC dc = GetDC(NULL);
        dpi = GetDeviceCaps(dc, LOGPIXELSX);
        ReleaseDC(NULL, dc);
    }
    return dpi > 0 ? dpi : 96;
}

int platDisplayMode(int index, int *w, int *h, int *bpp, int *hz)
{
    DEVMODEA dm;
    memset(&dm, 0, sizeof(dm));
    dm.dmSize = sizeof(dm);
    if (!EnumDisplaySettingsA(NULL, index < 0 ? ENUM_CURRENT_SETTINGS : (DWORD)index, &dm))
        return 0;
    *w = (int)dm.dmPelsWidth;
    *h = (int)dm.dmPelsHeight;
    *bpp = (int)dm.dmBitsPerPel;
    *hz = (int)dm.dmDisplayFrequency;
    return 1;
}

extern HWND g_hWnd;

void platErrorBoxGame(const char *text)
{
    MessageBoxA(g_hWnd, text, NULL, MB_ICONHAND);
}

/* (placeholder.c's resData, moved here unchanged) */
const unsigned char *platResource(int id, unsigned *size)
{
    HRSRC r = FindResourceA(NULL, MAKEINTRESOURCEA(id), MAKEINTRESOURCEA(10));     /* RT_RCDATA */
    HGLOBAL g;
    *size = 0;
    if (!r || !(g = LoadResource(NULL, r)))
        return NULL;
    *size = (unsigned)SizeofResource(NULL, r);
    return (const unsigned char *)LockResource(g);
}

/* ---- the network ids' system data (moved from src\net\netinst.c netIds unchanged) ---- */
int platSha256(const void *data, unsigned size, unsigned char out[32])
{
    BCRYPT_ALG_HANDLE alg = NULL;
    int ok = 0;
    if (BCryptOpenAlgorithmProvider(&alg, BCRYPT_SHA256_ALGORITHM, NULL, 0) >= 0) {
        ok = BCryptHash(alg, NULL, 0, (PUCHAR)data, size, out, 32) >= 0;
        BCryptCloseAlgorithmProvider(alg, 0);
    }
    return ok;
}

void platRandom(void *out, unsigned size)
{
    BCryptGenRandom(NULL, (PUCHAR)out, size, BCRYPT_USE_SYSTEM_PREFERRED_RNG);
}

static int macCompare(const void *a, const void *b)
{
    return memcmp(a, b, 6);
}

int platPhysicalMacs(unsigned char macs[][6], int max)
{
    ULONG size = 0;
    IP_ADAPTER_ADDRESSES *aa, *a;
    int nMacs = 0;
    GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST | GAA_FLAG_SKIP_DNS_SERVER, NULL,
                         NULL, &size);
    aa = size ? (IP_ADAPTER_ADDRESSES *)malloc(size) : NULL;
    if (aa && GetAdaptersAddresses(AF_UNSPEC, GAA_FLAG_SKIP_ANYCAST | GAA_FLAG_SKIP_MULTICAST |
                                   GAA_FLAG_SKIP_DNS_SERVER, NULL, aa, &size) == NO_ERROR)
        for (a = aa; a && nMacs < max; a = a->Next) {
            if (a->PhysicalAddressLength != 6 || a->IfType == IF_TYPE_SOFTWARE_LOOPBACK || a->IfType == IF_TYPE_TUNNEL)
                continue;
            if (wcsstr(a->Description, L"Virtual") || wcsstr(a->Description, L"Hyper-V") ||
                wcsstr(a->Description, L"VPN") || wcsstr(a->Description, L"Loopback") || (a->PhysicalAddress[0] & 2))
                continue;                   /* (virtual adapters; a locally administered MAC is not a physical one) */
            memcpy(macs[nMacs++], a->PhysicalAddress, 6);
        }
    free(aa);
    qsort(macs, (size_t)nMacs, 6, macCompare);
    return nMacs;
}

unsigned platSystemVolumeSerial(void)
{
    char sys[MAX_PATH];
    DWORD serial = 0;
    GetSystemWindowsDirectoryA(sys, sizeof(sys));
    sys[3] = 0;                             /* "C:\" */
    GetVolumeInformationA(sys, NULL, 0, &serial, NULL, NULL, NULL, 0);
    return serial;
}

int platMachineGuid(char *guid, int size)
{
    HKEY k;
    DWORD type, gsize = (DWORD)size;
    guid[0] = 0;
    if (RegOpenKeyExA(HKEY_LOCAL_MACHINE, "SOFTWARE\\Microsoft\\Cryptography", 0, KEY_READ | KEY_WOW64_64KEY, &k) ==
        ERROR_SUCCESS) {
        if (RegQueryValueExA(k, "MachineGuid", NULL, &type, (LPBYTE)guid, &gsize) != ERROR_SUCCESS || type != REG_SZ)
            guid[0] = 0;
        guid[size - 1] = 0;
        RegCloseKey(k);
    }
    return guid[0] != 0;
}
