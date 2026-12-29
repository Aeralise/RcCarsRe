/* The Vulkan backend's internal declarations (new code, not in the original; 2026-11-16).
 * vkrender.c   the D8BACKEND (d8be.h): device, swapchain, resources, pipelines, draws, targets, Present
 * vkmem.c      device memory: blocks per memory type, sub-allocated (no allocation per resource)
 * vkwin32.c    the only Win32 part: the surface's instance extension, the surface, the window's client size.
 *              A later SDL3 / Linux build replaces this one file (SDL_Vulkan_GetInstanceExtensions,
 *              SDL_Vulkan_CreateSurface, SDL_GetWindowSizeInPixels). */
#ifndef VKINT_H
#define VKINT_H

#define VK_NO_PROTOTYPES
#include "volk.h"

/* ---- vkwin32.c (the platform's window system) ---- */
int vkpInstanceExtensions(const char **names, int max);     /* the surface extensions; returns the count */
VkResult vkpCreateSurface(VkInstance inst, void *window, VkSurfaceKHR *out);
void vkpClientSize(void *window, int *w, int *h);           /* 0 x 0 while minimised */
double vkpNowMs(void);                                      /* a monotonic clock (the stats test aid) */

/* ---- vkmem.c ---- */
typedef struct VKALLOC {
    VkDeviceMemory mem;
    VkDeviceSize off, size;
    unsigned char *map;             /* host-visible: the mapped bytes at off; else NULL */
    int block;                      /* the block's index (-1: none) */
} VKALLOC;

void vkmInit(VkPhysicalDevice phys, VkDevice dev);
void vkmTerm(void);
/* memory for req of the wanted properties (host-visible ones are mapped); linear: buffers / linear images (kept in
 * blocks apart from the optimal images: bufferImageGranularity) */
int vkmAlloc(const VkMemoryRequirements *req, VkMemoryPropertyFlags want, int linear, VKALLOC *out);
void vkmFree(VKALLOC *a);
int vkmType(unsigned typeBits, VkMemoryPropertyFlags want);  /* -1: none */
void vkmStats(VkDeviceSize *used, int *blocks);

#endif
