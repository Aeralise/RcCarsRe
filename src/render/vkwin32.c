/* The Vulkan backend's window system part on Win32 (new code, not in the original): the surface extension, the
 * surface of the game's window, its client size. This is the only Win32 file of the Vulkan backend; the SDL3 / Linux
 * port replaces it (SDL_Vulkan_GetInstanceExtensions, SDL_Vulkan_CreateSurface, SDL_GetWindowSizeInPixels). The
 * Win32 surface function is fetched by name, so volk is built without platform defines. */
#include <windows.h>
#include "vkint.h"

int vkpInstanceExtensions(const char **names, int max)
{
    if (max < 2)
        return 0;
    names[0] = "VK_KHR_surface";
    names[1] = "VK_KHR_win32_surface";
    return 2;
}

typedef struct VKWIN32SURFACEINFO {     /* VkWin32SurfaceCreateInfoKHR (vulkan_win32.h, without its include) */
    VkStructureType sType;
    const void *pNext;
    VkFlags flags;
    HINSTANCE hinstance;
    HWND hwnd;
} VKWIN32SURFACEINFO;

typedef VkResult(VKAPI_PTR *PFNCREATEWIN32SURFACE)(VkInstance, const VKWIN32SURFACEINFO *, const VkAllocationCallbacks *,
                                                   VkSurfaceKHR *);

VkResult vkpCreateSurface(VkInstance inst, void *window, VkSurfaceKHR *out)
{
    VKWIN32SURFACEINFO ci;
    PFNCREATEWIN32SURFACE create = (PFNCREATEWIN32SURFACE)vkGetInstanceProcAddr(inst, "vkCreateWin32SurfaceKHR");
    if (!create)
        return VK_ERROR_EXTENSION_NOT_PRESENT;
    ZeroMemory(&ci, sizeof(ci));
    ci.sType = (VkStructureType)1000009000;     /* VK_STRUCTURE_TYPE_WIN32_SURFACE_CREATE_INFO_KHR */
    ci.hinstance = GetModuleHandleA(NULL);
    ci.hwnd = (HWND)window;
    return create(inst, &ci, NULL, out);
}

void vkpClientSize(void *window, int *w, int *h)
{
    RECT r;
    *w = *h = 0;
    if (!window || IsIconic((HWND)window) || !GetClientRect((HWND)window, &r))
        return;
    *w = r.right - r.left;
    *h = r.bottom - r.top;
}

double vkpNowMs(void)
{
    LARGE_INTEGER f, c;
    QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&c);
    return (double)c.QuadPart * 1000.0 / (double)f.QuadPart;
}
