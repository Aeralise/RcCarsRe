/* The Linux link probe (new code, not part of the game; 2026-11-17, _re\research\reimpl\linux.md): a small program
 * built from the rebuild's SDL3 platform layer (src\plat\plat_sdl.c), its Vulkan surface (src\render\vksdl.c) and
 * volk, cross-compiled for x86_64 Linux with tools\linux_link.bat. On a Linux machine (the Steam Deck) it opens the
 * game's window the way the game does, creates a Vulkan instance with SDL's surface extensions and the window's
 * surface, logs the window's pixel size and every message plat_sdl.c turns SDL's events into (the window procedure's
 * view), and quits on the window's close or after 10 s. It also builds on Windows (cl, with the SDL3 build's
 * library) for a check here. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "vkint.h"
#include "plat.h"

static int s_close;

#ifdef _WIN32
void __cdecl logMsg(const char *fmt, ...)
#else
void logMsg(const char *fmt, ...)
#endif
{
    va_list a;
    va_start(a, fmt);
    vprintf(fmt, a);
    va_end(a);
    printf("\n");
    fflush(stdout);
}

/* the window procedure's game half: here only printed */
int gmDispatchMsg(void *hwnd, unsigned msg, uintptr_t wp, intptr_t lp, intptr_t *res)
{
    (void)hwnd;
    *res = 0;
    logMsg("message 0x%04x wParam 0x%llx lParam 0x%llx", msg, (unsigned long long)wp, (unsigned long long)lp);
    if (msg == PLATM_CLOSE)
        s_close = 1;
    return 1;
}

/* (SplitInput's keyboard events: not used here) */
void inpKeyboardEvent(void *dev, unsigned dik, int down)
{
    (void)dev;
    logMsg("key 0x%02x %s (keyboard %p)", dik, down ? "down" : "up", dev);
}

void mouseCamMotion(int dx, int dy)
{
    (void)dx;
    (void)dy;
}

int main(int argc, char **argv)
{
    const char *ext[8];
    VkInstanceCreateInfo ici;
    VkApplicationInfo app;
    VkInstance inst = VK_NULL_HANDLE;
    VkSurfaceKHR surf = VK_NULL_HANDLE;
    int n, w = 0, h = 0, i;
    int64_t t0;
    (void)argc;
    (void)argv;
    if (!platSdlCreateWindow("RC Cars rebuild - Linux probe", 0, 0, 800, 600, 0, 1))
        return 1;
    platShowWindow(1);
    if (volkInitialize() != VK_SUCCESS) {
        logMsg("no Vulkan loader");
        platSdlDestroyWindow();
        return 2;
    }
    n = vkpInstanceExtensions(ext, 8);
    for (i = 0; i < n; i++)
        logMsg("instance extension %s", ext[i]);
    memset(&app, 0, sizeof(app));
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "RcCarsRe linuxprobe";
    app.apiVersion = VK_API_VERSION_1_3;
    memset(&ici, 0, sizeof(ici));
    ici.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ici.pApplicationInfo = &app;
    ici.enabledExtensionCount = (uint32_t)n;
    ici.ppEnabledExtensionNames = ext;
    if (vkCreateInstance(&ici, NULL, &inst) != VK_SUCCESS) {
        logMsg("vkCreateInstance failed");
        platSdlDestroyWindow();
        return 3;
    }
    volkLoadInstance(inst);
    logMsg("surface: %d", (int)vkpCreateSurface(inst, NULL, &surf));
    vkpClientSize(NULL, &w, &h);
    logMsg("client %d x %d", w, h);
    t0 = platCounter();
    while (!s_close && (platCounter() - t0) < 10 * platCounterFreq())
        platSdlPump(0);
    if (surf)
        vkDestroySurfaceKHR(inst, surf, NULL);
    vkDestroyInstance(inst, NULL);
    platSdlDestroyWindow();
    logMsg("done");
    return 0;
}
