/* The Vulkan backend's window system part on SDL3 (new code, not in the original; 2026-11-17): the three functions
 * of vkint.h that vkwin32.c gives on Win32, for the SDL3 platform build (build_game_sdl.bat, src\plat\plat_sdl.c).
 * The window is the platform layer's SDL window (created with SDL_WINDOW_VULKAN), whatever handle the renderer was
 * given (the HWND on Windows, which the Direct3D 11 fallback uses). */
#include "vkint.h"
#include <SDL3/SDL.h>
#include <SDL3/SDL_vulkan.h>
#include "plat.h"

#ifdef _WIN32
void __cdecl logMsg(const char *fmt, ...);
#else
void logMsg(const char *fmt, ...);
#endif

int vkpInstanceExtensions(const char **names, int max)
{
    Uint32 n = 0, i;
    const char *const *ext = SDL_Vulkan_GetInstanceExtensions(&n);
    if (!ext) {
        logMsg("vksdl: SDL_Vulkan_GetInstanceExtensions failed: %s", SDL_GetError());
        return 0;
    }
    for (i = 0; i < n && (int)i < max; i++)
        names[i] = ext[i];
    return (int)i;
}

VkResult vkpCreateSurface(VkInstance inst, void *window, VkSurfaceKHR *out)
{
    SDL_Window *w = (SDL_Window *)platSdlWindow();
    (void)window;
    if (!w || !SDL_Vulkan_CreateSurface(w, inst, NULL, out)) {
        logMsg("vksdl: SDL_Vulkan_CreateSurface failed: %s", SDL_GetError());
        return VK_ERROR_INITIALIZATION_FAILED;
    }
    return VK_SUCCESS;
}

void vkpClientSize(void *window, int *w, int *h)
{
    SDL_Window *win = (SDL_Window *)platSdlWindow();
    (void)window;
    *w = *h = 0;
    if (!win || (SDL_GetWindowFlags(win) & SDL_WINDOW_MINIMIZED))
        return;
    if (!SDL_GetWindowSizeInPixels(win, w, h))
        *w = *h = 0;
}

double vkpNowMs(void)
{
    return (double)SDL_GetPerformanceCounter() * 1000.0 / (double)SDL_GetPerformanceFrequency();
}
