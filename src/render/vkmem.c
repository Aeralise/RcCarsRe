/* The Vulkan backend's device memory (new code, not in the original): blocks of 64 MB (or one of the resource's
 * size when it is larger) per memory type and kind (linear: buffers; optimal: images, kept apart for
 * bufferImageGranularity), each with a first-fit free list; host-visible blocks stay mapped. A game texture or
 * buffer is not one vkAllocateMemory each (drivers allow about 4096 allocations). */
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "vkint.h"

#define BLOCK_SIZE (64u << 20)
#define MAX_BLOCKS 256

typedef struct RANGE {
    VkDeviceSize off, size;
} RANGE;

typedef struct BLOCK {
    VkDeviceMemory mem;
    VkDeviceSize size, used;
    unsigned type;
    int linear;
    unsigned char *map;
    RANGE *free;                    /* the free ranges, sorted by offset */
    int nFree, capFree;
} BLOCK;

static VkPhysicalDeviceMemoryProperties s_props;
static VkDevice s_dev;
static BLOCK s_blocks[MAX_BLOCKS];

void vkmInit(VkPhysicalDevice phys, VkDevice dev)
{
    s_dev = dev;
    vkGetPhysicalDeviceMemoryProperties(phys, &s_props);
    memset(s_blocks, 0, sizeof(s_blocks));
}

void vkmTerm(void)
{
    int i;
    for (i = 0; i < MAX_BLOCKS; i++) {
        if (s_blocks[i].mem)
            vkFreeMemory(s_dev, s_blocks[i].mem, NULL);
        free(s_blocks[i].free);
    }
    memset(s_blocks, 0, sizeof(s_blocks));
    s_dev = VK_NULL_HANDLE;
}

int vkmType(unsigned typeBits, VkMemoryPropertyFlags want)
{
    unsigned i;
    for (i = 0; i < s_props.memoryTypeCount; i++)
        if ((typeBits & (1u << i)) && (s_props.memoryTypes[i].propertyFlags & want) == want)
            return (int)i;
    return -1;
}

static int addFree(BLOCK *b, int at, VkDeviceSize off, VkDeviceSize size)
{
    if (b->nFree == b->capFree) {
        int cap = b->capFree ? b->capFree * 2 : 16;
        RANGE *r = (RANGE *)realloc(b->free, (size_t)cap * sizeof(RANGE));
        if (!r)
            return 0;
        b->free = r;
        b->capFree = cap;
    }
    memmove(&b->free[at + 1], &b->free[at], (size_t)(b->nFree - at) * sizeof(RANGE));
    b->free[at].off = off;
    b->free[at].size = size;
    b->nFree++;
    return 1;
}

static void removeFree(BLOCK *b, int at)
{
    memmove(&b->free[at], &b->free[at + 1], (size_t)(b->nFree - at - 1) * sizeof(RANGE));
    b->nFree--;
}

/* first fit in block b: the range's offset aligned; the gaps before / after stay free */
static int blockAlloc(BLOCK *b, VkDeviceSize size, VkDeviceSize align, VkDeviceSize *off)
{
    int i;
    for (i = 0; i < b->nFree; i++) {
        RANGE r = b->free[i];
        VkDeviceSize a = (r.off + align - 1) / align * align, end = r.off + r.size;
        if (a + size > end)
            continue;
        removeFree(b, i);
        if (end > a + size)
            addFree(b, i, a + size, end - (a + size));
        if (a > r.off)
            addFree(b, i, r.off, a - r.off);
        b->used += size;
        *off = a;
        return 1;
    }
    return 0;
}

int vkmAlloc(const VkMemoryRequirements *req, VkMemoryPropertyFlags want, int linear, VKALLOC *out)
{
    int type = vkmType(req->memoryTypeBits, want), i, freeSlot = -1;
    VkMemoryAllocateInfo ai;
    BLOCK *b;
    memset(out, 0, sizeof(*out));
    out->block = -1;
    if (type < 0 && (want & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT) && (want & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT))
        type = vkmType(req->memoryTypeBits, want & ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);   /* (no ReBAR) */
    if (type < 0 && (want & VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT))
        type = vkmType(req->memoryTypeBits, want & ~VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT);
    if (type < 0)
        return 0;
    for (i = 0; i < MAX_BLOCKS; i++) {
        b = &s_blocks[i];
        if (!b->mem) {
            if (freeSlot < 0)
                freeSlot = i;
            continue;
        }
        if (b->type == (unsigned)type && b->linear == linear && b->size - b->used >= req->size &&
            blockAlloc(b, req->size, req->alignment ? req->alignment : 1, &out->off))
            goto found;
    }
    if (freeSlot < 0) {
        logErr("vulkan: out of memory blocks");
        return 0;
    }
    i = freeSlot;
    b = &s_blocks[i];
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO;
    ai.allocationSize = req->size > BLOCK_SIZE / 2 ? req->size : BLOCK_SIZE;
    ai.memoryTypeIndex = (unsigned)type;
    if (vkAllocateMemory(s_dev, &ai, NULL, &b->mem) != VK_SUCCESS) {
        b->mem = VK_NULL_HANDLE;
        if (ai.allocationSize > req->size) {    /* (a smaller block: exactly the resource) */
            ai.allocationSize = req->size;
            if (vkAllocateMemory(s_dev, &ai, NULL, &b->mem) != VK_SUCCESS)
                b->mem = VK_NULL_HANDLE;
        }
        if (!b->mem) {
            logErr("vulkan: vkAllocateMemory(%llu, type %d) failed", (unsigned long long)ai.allocationSize, type);
            return 0;
        }
    }
    b->size = ai.allocationSize;
    b->used = 0;
    b->type = (unsigned)type;
    b->linear = linear;
    b->map = NULL;
    b->nFree = 0;
    if (s_props.memoryTypes[type].propertyFlags & VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT) {
        void *p = NULL;
        if (vkMapMemory(s_dev, b->mem, 0, VK_WHOLE_SIZE, 0, &p) != VK_SUCCESS) {
            vkFreeMemory(s_dev, b->mem, NULL);
            b->mem = VK_NULL_HANDLE;
            return 0;
        }
        b->map = (unsigned char *)p;
    }
    addFree(b, 0, 0, b->size);
    if (!blockAlloc(b, req->size, req->alignment ? req->alignment : 1, &out->off))
        return 0;
found:
    out->mem = b->mem;
    out->size = req->size;
    out->map = b->map ? b->map + out->off : NULL;
    out->block = i;
    return 1;
}

void vkmFree(VKALLOC *a)
{
    BLOCK *b;
    int i;
    VkDeviceSize off, size;
    if (!a || a->block < 0 || a->block >= MAX_BLOCKS || !s_blocks[a->block].mem) {
        if (a)
            a->block = -1;
        return;
    }
    b = &s_blocks[a->block];
    off = a->off;
    size = a->size;
    for (i = 0; i < b->nFree && b->free[i].off < off; i++)
        ;
    /* merge with the neighbours */
    if (i > 0 && b->free[i - 1].off + b->free[i - 1].size == off) {
        b->free[i - 1].size += size;
        if (i < b->nFree && off + size == b->free[i].off) {
            b->free[i - 1].size += b->free[i].size;
            removeFree(b, i);
        }
    } else if (i < b->nFree && off + size == b->free[i].off) {
        b->free[i].off = off;
        b->free[i].size += size;
    } else {
        addFree(b, i, off, size);
    }
    b->used -= size;
    a->block = -1;
    a->mem = VK_NULL_HANDLE;
    a->map = NULL;
}

void vkmStats(VkDeviceSize *used, int *blocks)
{
    int i;
    *used = 0;
    *blocks = 0;
    for (i = 0; i < MAX_BLOCKS; i++)
        if (s_blocks[i].mem) {
            *used += s_blocks[i].used;
            (*blocks)++;
        }
}
