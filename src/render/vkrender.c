/* The Vulkan backend of the Direct3D 8 device emulation (new code, not in the original; [Display] Renderer=vulkan,
 * 2026-11-16). d3d8emu.c is the front end (the Direct3D 8 state, the fixed-function decisions), d8be.h the interface;
 * the Direct3D 11 backend (d8d3d11.c) is the reference this one follows call by call.
 *
 * Vulkan 1.3 core: dynamic rendering (no render pass objects), the extended dynamic state (cull mode, front face,
 * topology, depth / stencil state, depth bias, the vertex stride are set per draw), so a pipeline is only the
 * shaders, the vertex layout (the FVF), the blend, the fill mode, the topology class and the target's formats.
 * The loader is volk (vulkan-1.dll at runtime, nothing linked); the window's surface is vkwin32.c's.
 *
 * - shaders: the GLSL ports of the HLSL (src\render\shaders, SPIR-V in vkshaders.h, tools\build_shaders.bat); the
 *   FVF's layout and the HLSL's PLIGHT / SH_ARRAY macros are specialization constants; the missing vertex inputs
 *   read a zero buffer (stride 0);
 * - constants: one ring per frame in flight (host-visible chunks of 4 MB); the six constant blocks (State, Xform,
 *   Shadow, Water, PLights, PLDraw) are dynamic uniform buffers of descriptor set 0, uploaded when they change; the
 *   textures are set 1 (the 4 stages as 2D and cube, the shadow maps, the water pass's), a new set from the frame's
 *   pool when they change;
 * - the frame: a scene image (multisampled with MSAA, sampled with FXAA) or, with AntiAlias=off, the final image
 *   directly, a depth image (D24S8, else D32S8); at Present the scene is resolved / FXAA'd into the final image of
 *   the game's resolution, which the frame dumps read and which is blitted (scaled when the window differs) into
 *   the swapchain image: FIFO with VSync, MAILBOX (else IMMEDIATE) without; the swapchain follows the window
 *   (resized, borderless, alt-tab, minimised: no image, the frame is drawn and dropped);
 * - Direct3D 8's coordinates: the viewport is flipped (negative height) so the clip space is Direct3D's; the front
 *   faces are clockwise on screen as in Direct3D; depth 0 .. 1 as in Direct3D;
 * - vertex / index buffers: the shadow copy (Lock) goes into a host-visible copy per frame in flight; a range
 *   rewritten after a draw of this frame read it goes, with the whole buffer, to the frame's ring (Direct3D 11's
 *   UpdateSubresource renaming);
 * - textures B8G8R8A8 (all the game's: d8CreateTexture takes BGRA rows), uploaded through staging buffers in the
 *   frame's command buffer; released resources wait until the frames in flight are done;
 * - the modern parts as in d8d3d11.c: realtime shadows (D32 arrays, a comparison sampler, the casters depth only
 *   with depth clamp), the reflections' render targets (a cube with mips made by blits, a 2D target), the water
 *   pass, SSAO, the point lights, AlphaCutout's stencil, GhostAlpha's blend factor.
 * - texture depth (modern, src\modern\texdepth.c): ps.frag's TDEPTH is the pipelines' specialization bit 4 while an
 *   option is on; set 1's binding 11 is the draw's depth map (a dummy otherwise), the water pass's images 12 .. 14.
 * Not on Vulkan: VR (d8Init falls back to Direct3D 11), RCCARSRE_GPUTIME (logged once).
 * Test aids: RCCARSRE_VKVALIDATION=1 enables VK_LAYER_KHRONOS_validation when it is installed (its messages go to
 * the log; never required); RCCARSRE_VKSTATS=1 logs per-frame counts and CPU times every 600 frames; RCCARSRE_VKFAIL=1
 * makes the start fail after the swapchain (the Direct3D 11 fallback on the same window). */
#include <ctype.h>
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "modern.h"
#include "d8be.h"
#include "devmode.h"
#include "vkint.h"
#include "vkshaders.h"
#include "plat.h"

/* (Linux diagnostics, plat.h) the blocking Vulkan calls as breadcrumbs of the crash / stall reports; the caller's
 * stage is put back after the call */
#define VKSTAGE(s, call) do { const char *prevStage_ = g_platStage; PLAT_STAGE(s); call; PLAT_STAGE(prevStage_); } \
    while (0)

#define FRAMES 2                    /* frames in flight */
#define CHUNK_SIZE (4u << 20)       /* a ring chunk */
#define VB_VERTS 0x10000
#define FAN_MAX 0x1000
#define SH_LAYERS 6                 /* 4 cascades + 2 head lamps (2026-12-04) */
#define MAX_SWAP 8
#define N_UBO 6                     /* State, Xform, Shadow, Water, PLights, PLDraw */
#define N_TEXB 16                   /* set 1's bindings (15: the emissive companion) */
#define STAGING_FLUSH (96u << 20)   /* staging bytes in one frame before it is flushed */

enum { UB_STATE, UB_XFORM, UB_SHADOW, UB_WATER, UB_PLIGHTS, UB_PLDRAW };
enum { PK_MAIN, PK_WATER, PK_SHADOW };      /* the pipelines' fragment stage: psmain, pswater, none */
enum { TG_FRAME, TG_RT, TG_SHADOW };        /* the target kinds (formats and samples) */

typedef struct VKIMG {
    VkImage img;
    VKALLOC mem;
    VkImageView view;               /* sampled: the whole image (depth aspect of a depth format) */
    VkImageView aview;              /* the attachment view of layer 0, mip 0 (2D images) */
    VkFormat fmt;
    int w, h, mips, layers, samples;
    VkImageAspectFlags aspect;      /* all of the format's aspects */
    VkImageLayout layout;           /* the whole image's (every mip and layer) */
} VKIMG;

typedef struct VKTEX {
    D8TEXTURE b;
    VKIMG im;
    VKIMG depth;                    /* render targets: their own depth */
    VkImageView face[6];            /* render cube: a 2D view of each face's level 0 */
    int rt;
    struct VKTEX *lprev, *lnext;    /* the live list (vkTerm frees what the game has not released) */
} VKTEX;
#define VT(t) ((VKTEX *)(t))

typedef struct VKBUF {
    D8BUFFER b;
    VkBuffer slot[FRAMES];          /* a host-visible copy per frame in flight */
    VKALLOC mem[FRAMES];
    unsigned ver[FRAMES];           /* the contents' version each slot has */
    unsigned serial;                /* the contents' version (every Unlock) */
    unsigned slotRead;              /* the frame number + 1 whose draws read this frame's slot (0: none) */
    int slotLo, slotHi;             /* the bytes they read */
    VkBuffer ringBuf;               /* a renamed copy in the ring of frame ringFrame - 1, version ringVer */
    VkDeviceSize ringOff;
    unsigned ringFrame, ringVer;
    struct VKBUF *lprev, *lnext;    /* the live list (vkTerm) */
} VKBUF;

static VKTEX *s_liveTex;            /* textures / buffers the game has not released yet */
static VKBUF *s_liveBuf;

typedef struct CHUNK {
    VkBuffer buf;
    VKALLOC mem;
    VkDescriptorSet uboSet;         /* set 0 over this chunk */
} CHUNK;

typedef struct DELETION {
    int kind;                       /* 0 image + view(s), 1 buffer */
    VKIMG im;
    VkImageView extra[6];
    VkBuffer buf;
    VKALLOC mem;
} DELETION;

typedef struct FRAME {
    VkCommandBuffer cmd;
    VkFence fence;
    VkSemaphore acquire;
    CHUNK *chunks;
    int nChunks, capChunks, curChunk;
    VkDeviceSize chunkPos;
    VkDescriptorPool *pools;
    int nPools, curPool;
    DELETION *del;
    int nDel, capDel;
    VkDeviceSize staging;
} FRAME;

typedef struct TARGET {
    VKIMG *color;                   /* NULL: depth only */
    VkImageView colorView;
    VKIMG *depth;
    VkImageView depthView;
    int w, h;
    int kind;                       /* TG_* */
} TARGET;

typedef struct PKEY {               /* a pipeline (memcmp'd: no padding left uninitialised) */
    unsigned fvf;                   /* 0: the pre-transformed 2D vertices */
    unsigned char kind, spec, wire, lines;
    unsigned char tgt, samples, blend, src;
    unsigned char dst, srcA, dstA, mask;
} PKEY;

typedef struct PIPE {
    PKEY key;
    VkPipeline p;
} PIPE;

static VkInstance s_inst;
static VkDebugUtilsMessengerEXT s_dbg;
static VkSurfaceKHR s_surface;
static VkPhysicalDevice s_phys;
static VkPhysicalDeviceProperties s_props;
static VkDevice s_dev;
static VkQueue s_queue;
static unsigned s_qfam;
static VkCommandPool s_cmdPool;
static FRAME s_fr[FRAMES];
static unsigned s_frameNo;          /* frames started */
static int s_inFrame;               /* the current frame's command buffer records */
static void *s_hwnd;
static int s_aniso, s_mirrorOnce, s_wideLines;
static VkFormat s_depthFmt;
static int s_depthSampled;          /* the depth format can be sampled (the water pass, SSAO) */

/* the swapchain */
static VkSwapchainKHR s_swap;
static VkImage s_swapImg[MAX_SWAP];
static VkSemaphore s_swapDone[MAX_SWAP];
static unsigned s_nSwap;
static VkFormat s_swapFmt;
static VkExtent2D s_swapExt;
static int s_swapVsync = -1, s_swapDirty;
static VkPresentModeKHR s_swapMode;

/* the frame's images */
static VKIMG s_scene;               /* MSAA / FXAA: the scene drawn into (else unused) */
static VKIMG s_final;               /* the game resolution's picture (AntiAlias=off: drawn into) */
static VKIMG s_depth;
static int s_fxaa;
static TARGET s_frameTgt, s_tgt;    /* the frame's target, the target drawn into now */
static int s_rendering;             /* a dynamic rendering scope is open on s_tgt */

/* layouts, pipelines, shaders */
static VkDescriptorSetLayout s_dslUbo, s_dslTex, s_dslPost;
static VkPipelineLayout s_plMain, s_plPost;
static VkDescriptorPool s_chunkPool;    /* the chunks' set 0 */
static VkShaderModule s_smVs2d, s_smVs3d, s_smPs, s_smWater, s_smWaterMs, s_smFs, s_smFxaa, s_smAo, s_smAoMs;
static VkShaderModule s_smPf;       /* tone mapping / bloom (shaders\postfx.frag) */
static PIPE *s_pipes;
static int s_nPipes, s_capPipes;
static VkPipelineCache s_pcache;

/* the dummies, the zero vertex buffer, the fans' indices */
static VKIMG s_dummy2d, s_dummyCube, s_dummyShadow;
static VkBuffer s_zeroBuf, s_fanBuf;
static VKALLOC s_zeroMem, s_fanMem;
static VkSampler s_smpPoint, s_smpLinear, s_smpCmp;

/* the samplers of the stage states (d8fSamplerKey) */
static struct { unsigned key; VkSampler s; } s_samplers[128];
static int s_nSamplers;

/* the per-draw state */
static unsigned s_uboDirty = 0x3f;
static VkDeviceSize s_uboOff[N_UBO];
static int s_uboChunk = -1;
static D8WATER s_water;
static CBPLIGHTS s_pl;
static int s_plOn, s_plReady;
static unsigned s_blendKey, s_depthKey, s_rasterKey;    /* applyState's (as the Direct3D 11 objects') */
static D8BLENDDESC s_blendD;
static D8DEPTHDESC s_depthD;
static D8RASTERDESC s_rasterD;
static int s_texDirty = 1;
static VkDescriptorSet s_texSet;
typedef struct TEXBIND { VkImageView v; VkSampler s; } TEXBIND;
static TEXBIND s_texCur[N_TEXB];
#define TEXSETS 4096
typedef struct TEXSET {
    unsigned frame;                 /* the frame number + 1 it was made in (older: free) */
    int n;
    TEXBIND want[N_TEXB];
    VkDescriptorSet set;
} TEXSET;
static TEXSET s_texSets[TEXSETS];   /* this frame's texture sets by their contents */
static int s_texCurN;
static VkPipeline s_curPipe;
static VkDescriptorSet s_boundTex, s_boundUbo;
static VkDeviceSize s_boundOff[N_UBO];
static int s_dynDirty = 1;
static int s_dynValid;            /* the dynamic states as last set are known (DYN s_dyn) */
static int s_vbCount, s_topoCur = -1;   /* (bindVertex / setTopology: the last ones; 0 / -1 unknown) */
static unsigned s_lastFvf = 0xffffffffu;

/* the modern parts */
static VKIMG s_sh, s_shs[2];
static VkImageView s_shLayer[SH_LAYERS], s_shsLayer[2][SH_LAYERS];
static int s_shSize, s_shLayers, s_shsSize[2], s_shCur = -1;
static float s_shSavedView[16], s_shSavedProj[16];
static TARGET s_shSavedTgt;         /* the target drawn into when the casters' pass began */
static int s_mainCutMarked;
static VKIMG s_wColor, s_wDepth;
static int s_wState, s_wW, s_wH;
static D8TEXTURE *s_wRefl;
static VKIMG s_aoColor, s_aoDepth, s_aoT[2];
static int s_aoState, s_aoHalfW, s_aoHalfH;
static VkPipeline s_aoPipe[3], s_fxaaPipe;
static VKIMG s_pfColor, s_pfT[2];   /* tone mapping / bloom: the frame's copy, the quarter-resolution pair */
static int s_pfState, s_pfQW, s_pfQH;
static VkPipeline s_pfPipe[3];
static VkBuffer s_rbBuf;            /* the read-back buffer */
static VKALLOC s_rbMem;
static VkDeviceSize s_rbSize;

/* test aid (RCCARSRE_VKSTATS=1): per-frame counts logged every 600 frames */
static struct {
    int on, frames;
    double draws, pipes, sets, scopes, barriers, copied, fenceMs, pipeMade, drawMs, presentMs, acqMs, subMs, presMs, texMs, uboMs, xfMs, applyMs;
} s_st = {-1};

static double nowMs(void)
{
    return vkpNowMs();
}

/* a test aid's environment variable is set to a number > 0 */
static int envOn(const char *name)
{
    const char *v = getenv(name);
    return v && atoi(v) > 0;
}

static int vkCheck(VkResult r, const char *what)
{
    if (r == VK_SUCCESS)
        return 1;
    logErr("vulkan: %s failed (%d)", what, (int)r);
    return 0;
}

/* ---- frames, the command buffer ---- */

static void destroyImage(VKIMG *im);
static void runDeletions(FRAME *f);
static void endRender(void);

static void ringReset(FRAME *f)
{
    f->curChunk = f->nChunks ? 0 : -1;
    f->chunkPos = 0;
}

/* the current frame's command buffer, recording (the frame starts here: its slot's fence waited for) */
static VkCommandBuffer cmd(void)
{
    FRAME *f = &s_fr[s_frameNo % FRAMES];
    VkCommandBufferBeginInfo bi;
    int i;
    double t0;
    if (s_inFrame)
        return f->cmd;
    t0 = s_st.on > 0 ? nowMs() : 0.0;
    VKSTAGE("vulkan: vkWaitForFences (frame in flight)", vkWaitForFences(s_dev, 1, &f->fence, VK_TRUE, UINT64_MAX));
    if (s_st.on > 0)
        s_st.fenceMs += nowMs() - t0;
    vkResetFences(s_dev, 1, &f->fence);
    runDeletions(f);
    for (i = 0; i < f->nPools; i++)
        vkResetDescriptorPool(s_dev, f->pools[i], 0);
    f->curPool = 0;
    ringReset(f);
    f->staging = 0;
    vkResetCommandBuffer(f->cmd, 0);
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f->cmd, &bi);
    s_inFrame = 1;
    s_rendering = 0;
    s_dynValid = 0;
    s_vbCount = 0;
    s_topoCur = -1;
    s_curPipe = VK_NULL_HANDLE;
    s_boundTex = s_boundUbo = VK_NULL_HANDLE;
    s_uboChunk = -1;
    s_uboDirty = 0x3f;
    s_texDirty = 1;
    s_texSet = VK_NULL_HANDLE;      /* (the frame's pools were reset: no set of an earlier frame is valid) */
    s_texCurN = 0;
    s_dynDirty = 1;
    return f->cmd;
}

static FRAME *frame(void)
{
    cmd();
    return &s_fr[s_frameNo % FRAMES];
}

/* the commands so far submitted and waited for; recording goes on in the same frame (read-backs) */
static void flushWait(void)
{
    FRAME *f = frame();
    VkSubmitInfo si;
    VkCommandBufferBeginInfo bi;
    endRender();
    vkEndCommandBuffer(f->cmd);
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &f->cmd;
    VKSTAGE("vulkan: vkQueueSubmit (flushWait)", vkQueueSubmit(s_queue, 1, &si, f->fence));
    VKSTAGE("vulkan: vkWaitForFences (flushWait)", vkWaitForFences(s_dev, 1, &f->fence, VK_TRUE, UINT64_MAX));
    vkResetFences(s_dev, 1, &f->fence);
    vkResetCommandBuffer(f->cmd, 0);
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO;
    bi.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
    vkBeginCommandBuffer(f->cmd, &bi);
    s_curPipe = VK_NULL_HANDLE;
    s_boundTex = s_boundUbo = VK_NULL_HANDLE;
    s_dynDirty = 1;
    s_dynValid = 0;
    s_vbCount = 0;
    s_topoCur = -1;
}

static void deferDelete(const DELETION *d)
{
    FRAME *f = &s_fr[s_frameNo % FRAMES];
    if (!s_inFrame) {               /* (between frames: this slot's frame starts next, after its fence) */
        f = &s_fr[s_frameNo % FRAMES];
    }
    if (f->nDel == f->capDel) {
        int cap = f->capDel ? f->capDel * 2 : 64;
        DELETION *n = (DELETION *)realloc(f->del, (size_t)cap * sizeof(DELETION));
        if (!n)
            return;
        f->del = n;
        f->capDel = cap;
    }
    f->del[f->nDel++] = *d;
}

static void runDeletions(FRAME *f)
{
    int i, k;
    for (i = 0; i < f->nDel; i++) {
        DELETION *d = &f->del[i];
        if (d->kind == 0) {
            for (k = 0; k < 6; k++)
                if (d->extra[k])
                    vkDestroyImageView(s_dev, d->extra[k], NULL);
            destroyImage(&d->im);
        } else {
            if (d->buf)
                vkDestroyBuffer(s_dev, d->buf, NULL);
            vkmFree(&d->mem);
        }
    }
    f->nDel = 0;
}

/* ---- images and buffers ---- */

static VkImageAspectFlags aspectOf(VkFormat f)
{
    switch (f) {
    case VK_FORMAT_D24_UNORM_S8_UINT:
    case VK_FORMAT_D32_SFLOAT_S8_UINT:
        return VK_IMAGE_ASPECT_DEPTH_BIT | VK_IMAGE_ASPECT_STENCIL_BIT;
    case VK_FORMAT_D32_SFLOAT:
        return VK_IMAGE_ASPECT_DEPTH_BIT;
    default:
        return VK_IMAGE_ASPECT_COLOR_BIT;
    }
}

static VkImageView makeView(VkImage img, VkFormat fmt, VkImageViewType type, VkImageAspectFlags aspect, int mip0,
                            int mips, int layer0, int layers)
{
    VkImageViewCreateInfo vi;
    VkImageView v = VK_NULL_HANDLE;
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_IMAGE_VIEW_CREATE_INFO;
    vi.image = img;
    vi.viewType = type;
    vi.format = fmt;
    vi.subresourceRange.aspectMask = aspect;
    vi.subresourceRange.baseMipLevel = (unsigned)mip0;
    vi.subresourceRange.levelCount = (unsigned)mips;
    vi.subresourceRange.baseArrayLayer = (unsigned)layer0;
    vi.subresourceRange.layerCount = (unsigned)layers;
    if (vkCreateImageView(s_dev, &vi, NULL, &v) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return v;
}

/* an image in device memory with its sampled view (cube: a cube view; arrays: a 2D array view) and, for the
 * attachments, the attachment view of layer 0 */
static int createImage(VKIMG *im, VkFormat fmt, int w, int h, int mips, int layers, int samples,
                       VkImageUsageFlags usage, int cube)
{
    VkImageCreateInfo ci;
    VkMemoryRequirements req;
    VkImageAspectFlags all = aspectOf(fmt), sampled = all & ~VK_IMAGE_ASPECT_STENCIL_BIT;
    memset(im, 0, sizeof(*im));
    im->mem.block = -1;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_IMAGE_CREATE_INFO;
    ci.flags = cube ? VK_IMAGE_CREATE_CUBE_COMPATIBLE_BIT : 0;
    ci.imageType = VK_IMAGE_TYPE_2D;
    ci.format = fmt;
    ci.extent.width = (unsigned)w;
    ci.extent.height = (unsigned)h;
    ci.extent.depth = 1;
    ci.mipLevels = (unsigned)mips;
    ci.arrayLayers = (unsigned)layers;
    ci.samples = (VkSampleCountFlagBits)samples;
    ci.tiling = VK_IMAGE_TILING_OPTIMAL;
    ci.usage = usage;
    ci.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.initialLayout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (vkCreateImage(s_dev, &ci, NULL, &im->img) != VK_SUCCESS) {
        im->img = VK_NULL_HANDLE;
        return 0;
    }
    vkGetImageMemoryRequirements(s_dev, im->img, &req);
    if (!vkmAlloc(&req, VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT, 0, &im->mem) ||
        vkBindImageMemory(s_dev, im->img, im->mem.mem, im->mem.off) != VK_SUCCESS) {
        destroyImage(im);
        return 0;
    }
    im->fmt = fmt;
    im->w = w;
    im->h = h;
    im->mips = mips;
    im->layers = layers;
    im->samples = samples;
    im->aspect = all;
    im->layout = VK_IMAGE_LAYOUT_UNDEFINED;
    if (usage & VK_IMAGE_USAGE_SAMPLED_BIT) {
        im->view = makeView(im->img, fmt, cube ? VK_IMAGE_VIEW_TYPE_CUBE
                                               : layers > 1 || fmt == VK_FORMAT_D32_SFLOAT ? VK_IMAGE_VIEW_TYPE_2D_ARRAY
                                                                                           : VK_IMAGE_VIEW_TYPE_2D,
                            sampled, 0, mips, 0, layers);
        if (!im->view) {
            destroyImage(im);
            return 0;
        }
    }
    if ((usage & (VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT)) && !cube &&
        layers == 1) {
        im->aview = makeView(im->img, fmt, VK_IMAGE_VIEW_TYPE_2D, all, 0, 1, 0, 1);
        if (!im->aview) {
            destroyImage(im);
            return 0;
        }
    }
    return 1;
}

static void destroyImage(VKIMG *im)
{
    if (im->aview)
        vkDestroyImageView(s_dev, im->aview, NULL);
    if (im->view)
        vkDestroyImageView(s_dev, im->view, NULL);
    if (im->img)
        vkDestroyImage(s_dev, im->img, NULL);
    vkmFree(&im->mem);
    memset(im, 0, sizeof(*im));
    im->mem.block = -1;
}

/* an image released after the frames in flight */
static void releaseImage(VKIMG *im, const VkImageView *extra, int nExtra)
{
    DELETION d;
    int k;
    if (!im->img)
        return;
    memset(&d, 0, sizeof(d));
    d.kind = 0;
    d.im = *im;
    for (k = 0; k < nExtra && k < 6; k++)
        d.extra[k] = extra[k];
    deferDelete(&d);
    memset(im, 0, sizeof(*im));
    im->mem.block = -1;
}

static int createBuffer(VkDeviceSize size, VkBufferUsageFlags usage, VkMemoryPropertyFlags props, VkBuffer *buf,
                        VKALLOC *mem)
{
    VkBufferCreateInfo bi;
    VkMemoryRequirements req;
    memset(&bi, 0, sizeof(bi));
    bi.sType = VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO;
    bi.size = size;
    bi.usage = usage;
    bi.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
    *buf = VK_NULL_HANDLE;
    if (vkCreateBuffer(s_dev, &bi, NULL, buf) != VK_SUCCESS)
        return 0;
    vkGetBufferMemoryRequirements(s_dev, *buf, &req);
    if (!vkmAlloc(&req, props, 1, mem) || vkBindBufferMemory(s_dev, *buf, mem->mem, mem->off) != VK_SUCCESS) {
        vkDestroyBuffer(s_dev, *buf, NULL);
        *buf = VK_NULL_HANDLE;
        vkmFree(mem);
        return 0;
    }
    return 1;
}

static void releaseBuffer(VkBuffer buf, VKALLOC *mem)
{
    DELETION d;
    if (!buf)
        return;
    memset(&d, 0, sizeof(d));
    d.kind = 1;
    d.buf = buf;
    d.mem = *mem;
    d.im.mem.block = -1;
    deferDelete(&d);
}

/* the image's layout (every mip and layer) changed; outside a rendering scope; a full barrier (simple and safe) */
static void layout(VKIMG *im, VkImageLayout nl)
{
    VkImageMemoryBarrier b;
    if (!im->img || im->layout == nl)
        return;
    endRender();
    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    b.oldLayout = im->layout;
    b.newLayout = nl;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = im->img;
    b.subresourceRange.aspectMask = im->aspect;
    b.subresourceRange.levelCount = VK_REMAINING_MIP_LEVELS;
    b.subresourceRange.layerCount = VK_REMAINING_ARRAY_LAYERS;
    vkCmdPipelineBarrier(cmd(), VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 0, NULL, 0,
                         NULL, 1, &b);
    im->layout = nl;
    s_st.barriers++;
}

/* a staging buffer for an upload in this frame (freed with the frame) */
static int staging(VkDeviceSize size, VkBuffer *buf, unsigned char **ptr)
{
    VKALLOC mem;
    FRAME *f;
    if (!createBuffer(size, VK_BUFFER_USAGE_TRANSFER_SRC_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, buf, &mem))
        return 0;
    *ptr = mem.map;
    f = frame();
    f->staging += size;
    releaseBuffer(*buf, &mem);      /* (used by this frame's commands only: freed when its slot comes again) */
    return 1;
}

static void maybeFlushStaging(void)
{
    if (frame()->staging > STAGING_FLUSH) {     /* (a level's load: the staging memory does not grow without end) */
        flushWait();
        runDeletions(&s_fr[s_frameNo % FRAMES]);
        frame()->staging = 0;
    }
}

/* ---- the ring (constants, the 2D vertices, renamed buffers) ---- */

static int chunkAdd(FRAME *f)
{
    CHUNK *c;
    VkDescriptorSetAllocateInfo ai;
    VkDescriptorBufferInfo bi[N_UBO];
    VkWriteDescriptorSet w;
    static const VkDeviceSize sizes[N_UBO] = {sizeof(CBSTATE), sizeof(CBXFORM), sizeof(D8SHADOWCASCADES),
                                              sizeof(D8WATER), sizeof(CBPLIGHTS), sizeof(CBPLDRAW)};
    int k;
    if (f->nChunks == f->capChunks) {
        int cap = f->capChunks ? f->capChunks * 2 : 4;
        CHUNK *n = (CHUNK *)realloc(f->chunks, (size_t)cap * sizeof(CHUNK));
        if (!n)
            return 0;
        f->chunks = n;
        f->capChunks = cap;
    }
    c = &f->chunks[f->nChunks];
    memset(c, 0, sizeof(*c));
    if (!createBuffer(CHUNK_SIZE, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT | VK_BUFFER_USAGE_INDEX_BUFFER_BIT |
                                      VK_BUFFER_USAGE_UNIFORM_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &c->buf, &c->mem))
        return 0;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorPool = s_chunkPool;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &s_dslUbo;
    if (vkAllocateDescriptorSets(s_dev, &ai, &c->uboSet) != VK_SUCCESS)
        return 0;
    for (k = 0; k < N_UBO; k++) {
        bi[k].buffer = c->buf;
        bi[k].offset = 0;
        bi[k].range = sizes[k];
    }
    memset(&w, 0, sizeof(w));
    w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w.dstSet = c->uboSet;
    w.dstBinding = 0;
    w.descriptorCount = N_UBO;
    w.descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    w.pBufferInfo = bi;
    vkUpdateDescriptorSets(s_dev, 1, &w, 0, NULL);
    f->nChunks++;
    return 1;
}

/* size bytes of the frame's ring; the chunk's index */
static unsigned char *ringAlloc(VkDeviceSize size, VkDeviceSize align, int *chunk, VkDeviceSize *off)
{
    FRAME *f = frame();
    VkDeviceSize a;
    if (size > CHUNK_SIZE)
        return NULL;
    if (f->curChunk < 0) {
        if (!f->nChunks && !chunkAdd(f))
            return NULL;
        f->curChunk = 0;
        f->chunkPos = 0;
    }
    a = (f->chunkPos + align - 1) / align * align;
    if (a + size > CHUNK_SIZE) {
        if (f->curChunk + 1 >= f->nChunks && !chunkAdd(f))
            return NULL;
        f->curChunk++;
        a = 0;
    }
    f->chunkPos = a + size;
    *chunk = f->curChunk;
    *off = a;
    return f->chunks[f->curChunk].mem.map + a;
}

/* ---- the dynamic rendering scope ---- */

static void endRender(void)
{
    if (!s_rendering)
        return;
    vkCmdEndRendering(s_fr[s_frameNo % FRAMES].cmd);
    s_rendering = 0;
}

static void beginRender(void)
{
    VkRenderingInfo ri;
    VkRenderingAttachmentInfo ca, da;
    VkMemoryBarrier mb;
    VkCommandBuffer c = cmd();
    if (s_rendering)
        return;
    if (s_tgt.color)
        layout(s_tgt.color, VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL);
    if (s_tgt.depth)
        layout(s_tgt.depth, VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL);
    /* (the attachments' writes of an earlier scope before this one's) */
    memset(&mb, 0, sizeof(mb));
    mb.sType = VK_STRUCTURE_TYPE_MEMORY_BARRIER;
    mb.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    mb.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT | VK_ACCESS_MEMORY_WRITE_BIT;
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, VK_PIPELINE_STAGE_ALL_COMMANDS_BIT, 0, 1, &mb, 0, NULL,
                         0, NULL);
    memset(&ri, 0, sizeof(ri));
    memset(&ca, 0, sizeof(ca));
    memset(&da, 0, sizeof(da));
    ri.sType = VK_STRUCTURE_TYPE_RENDERING_INFO;
    ri.renderArea.extent.width = (unsigned)s_tgt.w;
    ri.renderArea.extent.height = (unsigned)s_tgt.h;
    ri.layerCount = 1;
    if (s_tgt.color) {
        ca.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        ca.imageView = s_tgt.colorView;
        ca.imageLayout = VK_IMAGE_LAYOUT_COLOR_ATTACHMENT_OPTIMAL;
        ca.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        ca.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ri.colorAttachmentCount = 1;
        ri.pColorAttachments = &ca;
    }
    if (s_tgt.depth) {
        da.sType = VK_STRUCTURE_TYPE_RENDERING_ATTACHMENT_INFO;
        da.imageView = s_tgt.depthView;
        da.imageLayout = VK_IMAGE_LAYOUT_DEPTH_STENCIL_ATTACHMENT_OPTIMAL;
        da.loadOp = VK_ATTACHMENT_LOAD_OP_LOAD;
        da.storeOp = VK_ATTACHMENT_STORE_OP_STORE;
        ri.pDepthAttachment = &da;
        if (s_tgt.depth->aspect & VK_IMAGE_ASPECT_STENCIL_BIT)
            ri.pStencilAttachment = &da;
    }
    vkCmdBeginRendering(c, &ri);
    s_rendering = 1;
    s_st.scopes++;
    s_dynDirty = 1;
}

static void setTarget(const TARGET *t)
{
    endRender();
    s_tgt = *t;
    s_dynDirty = 1;
}

/* clears in the current target (the whole of it, or a rectangle) */
static void clearIn(int color, int depth, const float *c, float z, int x, int y, int w, int h)
{
    VkClearAttachment a[2];
    VkClearRect r;
    unsigned n = 0;
    if (w <= 0 || h <= 0)
        return;
    beginRender();
    memset(a, 0, sizeof(a));
    if (color && s_tgt.color) {
        a[n].aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        a[n].colorAttachment = 0;
        memcpy(a[n].clearValue.color.float32, c, 4 * sizeof(float));
        n++;
    }
    if (depth && s_tgt.depth) {
        a[n].aspectMask = s_tgt.depth->aspect;
        a[n].clearValue.depthStencil.depth = z;
        a[n].clearValue.depthStencil.stencil = 0;
        n++;
    }
    if (!n)
        return;
    memset(&r, 0, sizeof(r));
    r.rect.offset.x = x;
    r.rect.offset.y = y;
    r.rect.extent.width = (unsigned)w;
    r.rect.extent.height = (unsigned)h;
    r.layerCount = 1;
    vkCmdClearAttachments(cmd(), n, a, 1, &r);
}

/* ---- pipelines ---- */

static VkShaderModule shaderModule(const uint32_t *code, size_t bytes)
{
    VkShaderModuleCreateInfo ci;
    VkShaderModule m = VK_NULL_HANDLE;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SHADER_MODULE_CREATE_INFO;
    ci.codeSize = bytes;
    ci.pCode = code;
    { extern unsigned g_hitchCount[4]; g_hitchCount[2]++; }    /* (RCCARSRE_HITCHLOG, gmwin.c) */
    if (vkCreateShaderModule(s_dev, &ci, NULL, &m) != VK_SUCCESS)
        return VK_NULL_HANDLE;
    return m;
}

static VkBlendFactor blendFactor(int b)
{
    switch (b) {
    case D8B_ZERO: return VK_BLEND_FACTOR_ZERO;
    case D8B_ONE: return VK_BLEND_FACTOR_ONE;
    case D8B_SRC_COLOR: return VK_BLEND_FACTOR_SRC_COLOR;
    case D8B_INV_SRC_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_SRC_COLOR;
    case D8B_SRC_ALPHA: return VK_BLEND_FACTOR_SRC_ALPHA;
    case D8B_INV_SRC_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_SRC_ALPHA;
    case D8B_DEST_ALPHA: return VK_BLEND_FACTOR_DST_ALPHA;
    case D8B_INV_DEST_ALPHA: return VK_BLEND_FACTOR_ONE_MINUS_DST_ALPHA;
    case D8B_DEST_COLOR: return VK_BLEND_FACTOR_DST_COLOR;
    case D8B_INV_DEST_COLOR: return VK_BLEND_FACTOR_ONE_MINUS_DST_COLOR;
    case D8B_SRC_ALPHA_SAT: return VK_BLEND_FACTOR_SRC_ALPHA_SATURATE;
    case D8B_BLEND_FACTOR: return VK_BLEND_FACTOR_CONSTANT_COLOR;
    case D8B_INV_BLEND_FACTOR: return VK_BLEND_FACTOR_ONE_MINUS_CONSTANT_COLOR;
    }
    return VK_BLEND_FACTOR_ONE;
}

static const VkDynamicState s_dynStates[] = {
    VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR, VK_DYNAMIC_STATE_CULL_MODE, VK_DYNAMIC_STATE_FRONT_FACE,
    VK_DYNAMIC_STATE_PRIMITIVE_TOPOLOGY, VK_DYNAMIC_STATE_DEPTH_TEST_ENABLE, VK_DYNAMIC_STATE_DEPTH_WRITE_ENABLE,
    VK_DYNAMIC_STATE_DEPTH_COMPARE_OP, VK_DYNAMIC_STATE_STENCIL_TEST_ENABLE, VK_DYNAMIC_STATE_STENCIL_OP,
    VK_DYNAMIC_STATE_STENCIL_COMPARE_MASK, VK_DYNAMIC_STATE_STENCIL_WRITE_MASK, VK_DYNAMIC_STATE_STENCIL_REFERENCE,
    VK_DYNAMIC_STATE_DEPTH_BIAS, VK_DYNAMIC_STATE_DEPTH_BIAS_ENABLE, VK_DYNAMIC_STATE_BLEND_CONSTANTS,
    VK_DYNAMIC_STATE_VERTEX_INPUT_BINDING_STRIDE, VK_DYNAMIC_STATE_LINE_WIDTH};

/* the vertex layout of an FVF (D3DFVF_XYZ with NORMAL, DIFFUSE, SPECULAR, 0 - 4 texture sets of 1 - 4 floats; as
 * d8d3d11.c fvfShader); 0: not one the shaders take */
static int fvfLayout(unsigned fvf, VkVertexInputAttributeDescription *at, int *spec)
{
    static const VkFormat fmts[4] = {VK_FORMAT_R32G32_SFLOAT, VK_FORMAT_R32G32B32_SFLOAT, VK_FORMAT_R32G32B32A32_SFLOAT,
                                     VK_FORMAT_R32_SFLOAT};
    static const unsigned bytes[4] = {8, 12, 16, 4};
    unsigned off = 12;
    int nTex = (int)(fvf >> 8 & 0xf), i;
    if ((fvf & 0xe) != 2 || nTex > 4)
        return 0;
    for (i = 0; i < 7; i++) {           /* the missing inputs: the zero buffer (binding 1) */
        at[i].location = (unsigned)i;
        at[i].binding = 1;
        at[i].format = VK_FORMAT_R32G32B32A32_SFLOAT;
        at[i].offset = 0;
    }
    at[0].binding = 0;
    at[0].format = VK_FORMAT_R32G32B32_SFLOAT;
    memset(spec, 0, 7 * sizeof(int));
    if (fvf & 0x10) {
        at[1].binding = 0;
        at[1].format = VK_FORMAT_R32G32B32_SFLOAT;
        at[1].offset = off;
        off += 12;
        spec[0] = 1;
    }
    if (fvf & 0x40) {
        at[2].binding = 0;
        at[2].format = VK_FORMAT_R8G8B8A8_UNORM;
        at[2].offset = off;
        off += 4;
        spec[1] = 1;
    }
    if (fvf & 0x80)
        off += 4;                       /* the specular colour is not used */
    for (i = 0; i < nTex; i++) {
        unsigned sz = fvf >> (16 + 2 * i) & 3;
        at[3 + i].binding = 0;
        at[3 + i].format = fmts[sz];
        at[3 + i].offset = off;
        off += bytes[sz];
        spec[3 + i] = (int)sz;
    }
    spec[2] = nTex;
    return 1;
}

static VkPipeline makePipeline(const PKEY *k)
{
    VkGraphicsPipelineCreateInfo pi;
    VkPipelineShaderStageCreateInfo st[2];
    VkPipelineVertexInputStateCreateInfo vi;
    VkVertexInputBindingDescription vb[2];
    VkVertexInputAttributeDescription at[7];
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendStateCreateInfo cb;
    VkPipelineColorBlendAttachmentState ba;
    VkPipelineDynamicStateCreateInfo dy;
    VkPipelineRenderingCreateInfo rinfo;
    VkSpecializationInfo vsSpec, fsSpec;
    VkSpecializationMapEntry me[7];
    int vspec[7], fspec[3], i, nst = 1;
    VkFormat colorFmt = VK_FORMAT_B8G8R8A8_UNORM;
    VkPipeline p = VK_NULL_HANDLE;
    memset(&pi, 0, sizeof(pi));
    memset(st, 0, sizeof(st));
    memset(&vi, 0, sizeof(vi));
    memset(vb, 0, sizeof(vb));
    for (i = 0; i < 7; i++) {
        me[i].constantID = (unsigned)i;
        me[i].offset = (unsigned)(i * 4);
        me[i].size = 4;
    }
    st[0].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].pName = "main";
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    vi.pVertexBindingDescriptions = vb;
    vi.pVertexAttributeDescriptions = at;
    if (!k->fvf) {                  /* D3DFVF_XYZRHW | DIFFUSE | TEX2 */
        st[0].module = s_smVs2d;
        vb[0].binding = 0;
        vb[0].stride = sizeof(D8VERTEX);
        memset(at, 0, sizeof(at));
        at[0].location = 0, at[0].format = VK_FORMAT_R32G32B32A32_SFLOAT, at[0].offset = 0;
        at[1].location = 1, at[1].format = VK_FORMAT_R8G8B8A8_UNORM, at[1].offset = 16;
        at[2].location = 2, at[2].format = VK_FORMAT_R32G32_SFLOAT, at[2].offset = 20;
        at[3].location = 3, at[3].format = VK_FORMAT_R32G32_SFLOAT, at[3].offset = 28;
        vi.vertexBindingDescriptionCount = 1;
        vi.vertexAttributeDescriptionCount = 4;
    } else {
        if (!fvfLayout(k->fvf, at, vspec))
            return VK_NULL_HANDLE;
        st[0].module = s_smVs3d;
        vsSpec.mapEntryCount = 7;
        vsSpec.pMapEntries = me;
        vsSpec.dataSize = sizeof(vspec);
        vsSpec.pData = vspec;
        st[0].pSpecializationInfo = &vsSpec;
        vb[0].binding = 0;
        vb[0].stride = 0;           /* (dynamic) */
        vb[1].binding = 1;
        vb[1].stride = 0;           /* the zero buffer */
        vi.vertexBindingDescriptionCount = 2;
        vi.vertexAttributeDescriptionCount = 7;
    }
    if (k->kind != PK_SHADOW) {
        st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
        st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
        st[1].pName = "main";
        st[1].module = k->kind == PK_WATER ? (k->samples > 1 ? s_smWaterMs : s_smWater) : s_smPs;
        if (k->kind == PK_MAIN) {
            fspec[0] = (k->spec & 1) != 0;
            fspec[1] = (k->spec & 2) != 0;
            fspec[2] = (k->spec & 4) != 0;
            fsSpec.mapEntryCount = 3;
            fsSpec.pMapEntries = me;
            fsSpec.dataSize = sizeof(fspec);
            fsSpec.pData = fspec;
            st[1].pSpecializationInfo = &fsSpec;
        }
        nst = 2;
    }
    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = k->lines ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = vp.scissorCount = 1;
    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.depthClampEnable = k->tgt == TG_SHADOW ? VK_TRUE : VK_FALSE;    /* (the casters: no depth clip) */
    rs.polygonMode = k->wire ? VK_POLYGON_MODE_LINE : VK_POLYGON_MODE_FILL;
    rs.lineWidth = 1.0f;
    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = (VkSampleCountFlagBits)(k->samples ? k->samples : 1);
    memset(&ds, 0, sizeof(ds));
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    memset(&ba, 0, sizeof(ba));
    ba.blendEnable = k->blend ? VK_TRUE : VK_FALSE;
    ba.srcColorBlendFactor = blendFactor(k->src);
    ba.dstColorBlendFactor = blendFactor(k->dst);
    ba.colorBlendOp = VK_BLEND_OP_ADD;
    ba.srcAlphaBlendFactor = blendFactor(k->srcA);
    ba.dstAlphaBlendFactor = blendFactor(k->dstA);
    ba.alphaBlendOp = VK_BLEND_OP_ADD;
    ba.colorWriteMask = k->mask;
    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = k->tgt == TG_SHADOW ? 0 : 1;
    cb.pAttachments = &ba;
    memset(&dy, 0, sizeof(dy));
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = sizeof(s_dynStates) / sizeof(s_dynStates[0]);
    dy.pDynamicStates = s_dynStates;
    memset(&rinfo, 0, sizeof(rinfo));
    rinfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    if (k->tgt == TG_SHADOW) {
        rinfo.depthAttachmentFormat = VK_FORMAT_D32_SFLOAT;
    } else {
        rinfo.colorAttachmentCount = 1;
        rinfo.pColorAttachmentFormats = &colorFmt;
        rinfo.depthAttachmentFormat = s_depthFmt;
        rinfo.stencilAttachmentFormat = s_depthFmt;
    }
    pi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pi.pNext = &rinfo;
    pi.stageCount = (unsigned)nst;
    pi.pStages = st;
    pi.pVertexInputState = &vi;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy;
    pi.layout = s_plMain;
    {
        VkResult pr;
        { extern unsigned g_hitchCount[4]; g_hitchCount[1]++; }    /* (RCCARSRE_HITCHLOG, gmwin.c) */
        VKSTAGE("vulkan: vkCreateGraphicsPipelines (main)", pr = vkCreateGraphicsPipelines(s_dev, s_pcache, 1, &pi,
                                                                                           NULL, &p));
        if (pr != VK_SUCCESS)
            p = VK_NULL_HANDLE;
    }
    if (p == VK_NULL_HANDLE) {
        logErr("vulkan: no pipeline (FVF 0x%x, kind %d)", k->fvf, k->kind);
        return VK_NULL_HANDLE;
    }
    logLevel(6, "vulkan: pipeline %d: FVF 0x%x kind %d spec %d wire %d lines %d target %d samples %d blend %d %d %d "
                "%d %d mask %d\n", s_nPipes, k->fvf, k->kind, k->spec, k->wire, k->lines, k->tgt, k->samples, k->blend,
             k->src, k->dst, k->srcA, k->dstA, k->mask);
    return p;
}

static VkPipeline pipeline(const PKEY *k)
{
    int i;
    for (i = 0; i < s_nPipes; i++)
        if (!memcmp(&s_pipes[i].key, k, sizeof(*k)))
            return s_pipes[i].p;
    if (s_nPipes == s_capPipes) {
        int cap = s_capPipes ? s_capPipes * 2 : 64;
        PIPE *n = (PIPE *)realloc(s_pipes, (size_t)cap * sizeof(PIPE));
        if (!n)
            return VK_NULL_HANDLE;
        s_pipes = n;
        s_capPipes = cap;
    }
    s_pipes[s_nPipes].key = *k;
    s_pipes[s_nPipes].p = makePipeline(k);
    s_st.pipeMade++;
    return s_pipes[s_nPipes++].p;
}

/* a full-screen pass's pipeline (fs.vert + frag): target format, samples, blend: 0 none, 1 SSAO's (ZERO, SRC_COLOR) */
static VkPipeline postPipeline(VkShaderModule frag, int pass, VkFormat fmt, int samples, int blend)
{
    VkGraphicsPipelineCreateInfo pi;
    VkPipelineShaderStageCreateInfo st[2];
    VkPipelineVertexInputStateCreateInfo vi;
    VkPipelineInputAssemblyStateCreateInfo ia;
    VkPipelineViewportStateCreateInfo vp;
    VkPipelineRasterizationStateCreateInfo rs;
    VkPipelineMultisampleStateCreateInfo ms;
    VkPipelineDepthStencilStateCreateInfo ds;
    VkPipelineColorBlendStateCreateInfo cb;
    VkPipelineColorBlendAttachmentState ba;
    VkPipelineDynamicStateCreateInfo dy;
    VkPipelineRenderingCreateInfo rinfo;
    VkSpecializationInfo sp;
    VkSpecializationMapEntry me;
    VkDynamicState dyn[2] = {VK_DYNAMIC_STATE_VIEWPORT, VK_DYNAMIC_STATE_SCISSOR};
    VkPipeline p = VK_NULL_HANDLE;
    memset(&pi, 0, sizeof(pi));
    memset(st, 0, sizeof(st));
    st[0].sType = st[1].sType = VK_STRUCTURE_TYPE_PIPELINE_SHADER_STAGE_CREATE_INFO;
    st[0].stage = VK_SHADER_STAGE_VERTEX_BIT;
    st[0].module = s_smFs;
    st[0].pName = "main";
    st[1].stage = VK_SHADER_STAGE_FRAGMENT_BIT;
    st[1].module = frag;
    st[1].pName = "main";
    me.constantID = 0;
    me.offset = 0;
    me.size = 4;
    sp.mapEntryCount = 1;
    sp.pMapEntries = &me;
    sp.dataSize = sizeof(int);
    sp.pData = &pass;
    st[1].pSpecializationInfo = &sp;
    memset(&vi, 0, sizeof(vi));
    vi.sType = VK_STRUCTURE_TYPE_PIPELINE_VERTEX_INPUT_STATE_CREATE_INFO;
    memset(&ia, 0, sizeof(ia));
    ia.sType = VK_STRUCTURE_TYPE_PIPELINE_INPUT_ASSEMBLY_STATE_CREATE_INFO;
    ia.topology = VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    memset(&vp, 0, sizeof(vp));
    vp.sType = VK_STRUCTURE_TYPE_PIPELINE_VIEWPORT_STATE_CREATE_INFO;
    vp.viewportCount = vp.scissorCount = 1;
    memset(&rs, 0, sizeof(rs));
    rs.sType = VK_STRUCTURE_TYPE_PIPELINE_RASTERIZATION_STATE_CREATE_INFO;
    rs.polygonMode = VK_POLYGON_MODE_FILL;
    rs.cullMode = VK_CULL_MODE_NONE;
    rs.lineWidth = 1.0f;
    memset(&ms, 0, sizeof(ms));
    ms.sType = VK_STRUCTURE_TYPE_PIPELINE_MULTISAMPLE_STATE_CREATE_INFO;
    ms.rasterizationSamples = (VkSampleCountFlagBits)samples;
    memset(&ds, 0, sizeof(ds));
    ds.sType = VK_STRUCTURE_TYPE_PIPELINE_DEPTH_STENCIL_STATE_CREATE_INFO;
    memset(&ba, 0, sizeof(ba));
    ba.colorWriteMask = 0xf;
    if (blend) {
        ba.blendEnable = VK_TRUE;
        ba.srcColorBlendFactor = VK_BLEND_FACTOR_ZERO;
        ba.dstColorBlendFactor = VK_BLEND_FACTOR_SRC_COLOR;
        ba.colorBlendOp = VK_BLEND_OP_ADD;
        ba.srcAlphaBlendFactor = VK_BLEND_FACTOR_ZERO;
        ba.dstAlphaBlendFactor = VK_BLEND_FACTOR_ONE;
        ba.alphaBlendOp = VK_BLEND_OP_ADD;
        ba.colorWriteMask = 7;      /* (rgb) */
    }
    memset(&cb, 0, sizeof(cb));
    cb.sType = VK_STRUCTURE_TYPE_PIPELINE_COLOR_BLEND_STATE_CREATE_INFO;
    cb.attachmentCount = 1;
    cb.pAttachments = &ba;
    memset(&dy, 0, sizeof(dy));
    dy.sType = VK_STRUCTURE_TYPE_PIPELINE_DYNAMIC_STATE_CREATE_INFO;
    dy.dynamicStateCount = 2;
    dy.pDynamicStates = dyn;
    memset(&rinfo, 0, sizeof(rinfo));
    rinfo.sType = VK_STRUCTURE_TYPE_PIPELINE_RENDERING_CREATE_INFO;
    rinfo.colorAttachmentCount = 1;
    rinfo.pColorAttachmentFormats = &fmt;
    pi.sType = VK_STRUCTURE_TYPE_GRAPHICS_PIPELINE_CREATE_INFO;
    pi.pNext = &rinfo;
    pi.stageCount = 2;
    pi.pStages = st;
    pi.pVertexInputState = &vi;
    pi.pInputAssemblyState = &ia;
    pi.pViewportState = &vp;
    pi.pRasterizationState = &rs;
    pi.pMultisampleState = &ms;
    pi.pDepthStencilState = &ds;
    pi.pColorBlendState = &cb;
    pi.pDynamicState = &dy;
    pi.layout = s_plPost;
    {
        VkResult pr;
        VKSTAGE("vulkan: vkCreateGraphicsPipelines (post)", pr = vkCreateGraphicsPipelines(s_dev, s_pcache, 1, &pi,
                                                                                           NULL, &p));
        if (pr != VK_SUCCESS)
            return VK_NULL_HANDLE;
    }
    return p;
}

/* ---- samplers ---- */

static VkSamplerAddressMode addressMode(int a)
{
    switch (a) {
    case 2: return VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    case 3: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    case 4: return VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER;
    case 5: return s_mirrorOnce ? VK_SAMPLER_ADDRESS_MODE_MIRROR_CLAMP_TO_EDGE : VK_SAMPLER_ADDRESS_MODE_MIRRORED_REPEAT;
    }
    return VK_SAMPLER_ADDRESS_MODE_REPEAT;
}

static struct { unsigned key; VkSampler s; } s_stageSmp[D8_STAGES];  /* each stage's last (a fast path) */

static VkSampler stageSampler(int s)
{
    unsigned key = d8fSamplerKey(s);
    VkSamplerCreateInfo ci;
    D8SAMPLERDESC d;
    VkSampler smp = VK_NULL_HANDLE;
    int i;
    if (s_stageSmp[s].s && s_stageSmp[s].key == key)
        return s_stageSmp[s].s;
    for (i = 0; i < s_nSamplers; i++)
        if (s_samplers[i].key == key) {
            s_stageSmp[s].key = key;
            s_stageSmp[s].s = s_samplers[i].s;
            return s_samplers[i].s;
        }
    if (s_nSamplers == (int)(sizeof(s_samplers) / sizeof(s_samplers[0])))
        return s_samplers[0].s;
    d8fSamplerDesc(s, &d);
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    ci.magFilter = d.magLinear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.minFilter = d.minLinear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.mipmapMode = d.mipLinear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ci.addressModeU = addressMode(d.addressU);
    ci.addressModeV = addressMode(d.addressV);
    ci.addressModeW = VK_SAMPLER_ADDRESS_MODE_REPEAT;
    ci.mipLodBias = d.lodBias;
    if (ci.mipLodBias > s_props.limits.maxSamplerLodBias)
        ci.mipLodBias = s_props.limits.maxSamplerLodBias;
    if (ci.mipLodBias < -s_props.limits.maxSamplerLodBias)
        ci.mipLodBias = -s_props.limits.maxSamplerLodBias;
    ci.anisotropyEnable = d.aniso && s_aniso ? VK_TRUE : VK_FALSE;
    ci.maxAnisotropy = (float)d.maxAniso;
    if (ci.maxAnisotropy > s_props.limits.maxSamplerAnisotropy)
        ci.maxAnisotropy = s_props.limits.maxSamplerAnisotropy;
    ci.minLod = 0.0f;
    ci.maxLod = d.maxLod >= FLT_MAX ? VK_LOD_CLAMP_NONE : d.maxLod;
    ci.borderColor = VK_BORDER_COLOR_FLOAT_TRANSPARENT_BLACK;
    if (vkCreateSampler(s_dev, &ci, NULL, &smp) != VK_SUCCESS)
        return s_smpPoint;
    s_samplers[s_nSamplers].key = key;
    s_samplers[s_nSamplers++].s = smp;
    return smp;
}

static VkSampler simpleSampler(int linear, int compare)
{
    VkSamplerCreateInfo ci;
    VkSampler s = VK_NULL_HANDLE;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SAMPLER_CREATE_INFO;
    ci.magFilter = ci.minFilter = linear ? VK_FILTER_LINEAR : VK_FILTER_NEAREST;
    ci.mipmapMode = linear ? VK_SAMPLER_MIPMAP_MODE_LINEAR : VK_SAMPLER_MIPMAP_MODE_NEAREST;
    ci.addressModeU = ci.addressModeV = ci.addressModeW =
        compare ? VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_BORDER : VK_SAMPLER_ADDRESS_MODE_CLAMP_TO_EDGE;
    ci.maxLod = compare ? 0.0f : VK_LOD_CLAMP_NONE;
    ci.compareEnable = compare ? VK_TRUE : VK_FALSE;
    ci.compareOp = VK_COMPARE_OP_LESS_OR_EQUAL;    /* (the shadow map: lit where the reference <= the stored depth) */
    ci.borderColor = VK_BORDER_COLOR_FLOAT_OPAQUE_WHITE;
    vkCreateSampler(s_dev, &ci, NULL, &s);
    return s;
}

/* ---- the draw state ---- */

/* the states of the Direct3D 8 values (as d8d3d11.c applyState: only when the front end marked them dirty) */
static void applyState(void)
{
    if (!g_d8.dirty)
        return;
    g_d8.dirty = 0;
    d8fStateConstants();
    s_uboDirty |= 1u << UB_STATE;
    s_texDirty = 1;
    g_d8.stMode = g_d8.cutMark ? 1 : 0;
    s_blendKey = d8fBlendKey();
    d8fBlendDesc(s_blendKey, &s_blendD);
    s_depthKey = d8fDepthKey();
    d8fDepthDesc(s_depthKey, &s_depthD);
    s_rasterKey = d8fRasterKey();
    d8fRasterDesc(s_rasterKey, &s_rasterD);
    s_dynDirty = 1;
}

/* AlphaCutout's two-pass draw: the stencil mode changed (as d8d3d11.c stencilMode) */
static void stencilMode(int mode)
{
    g_d8.stMode = mode;
    s_depthKey = d8fDepthKey();
    d8fDepthDesc(s_depthKey, &s_depthD);
    s_dynDirty = 1;
}

static const void *uboData(int k, VkDeviceSize *size)
{
    switch (k) {
    case UB_STATE: *size = sizeof(CBSTATE); return &g_d8.cb;
    case UB_XFORM: *size = sizeof(CBXFORM); return &g_d8.xf;
    case UB_SHADOW: *size = sizeof(D8SHADOWCASCADES); return &g_d8.shc;
    case UB_WATER: *size = sizeof(D8WATER); return &s_water;
    case UB_PLIGHTS: *size = sizeof(CBPLIGHTS); return &s_pl;
    }
    *size = sizeof(CBPLDRAW);
    return &g_d8.plDraw;
}

/* the changed constant blocks into the ring; set 0 bound with their offsets */
static int bindUbos(void)
{
    VkDeviceSize align = s_props.limits.minUniformBufferOffsetAlignment;
    int k, again, chunk = -1;
    FRAME *f = frame();
    if (align < 16)
        align = 16;
    do {
        again = 0;
        for (k = 0; k < N_UBO; k++) {
            VkDeviceSize size, off;
            const void *src;
            unsigned char *dst;
            if (!(s_uboDirty & (1u << k)) && s_uboChunk >= 0)
                continue;
            src = uboData(k, &size);
            dst = ringAlloc(size, align, &chunk, &off);
            if (!dst)
                return 0;
            if (s_uboChunk >= 0 && chunk != s_uboChunk) {  /* (a new chunk: every block again in it) */
                s_uboChunk = chunk;
                s_uboDirty = 0x3f;
                again = 1;
                break;
            }
            s_uboChunk = chunk;
            memcpy(dst, src, (size_t)size);
            s_uboOff[k] = off;
            s_uboDirty &= ~(1u << k);
        }
    } while (again);
    if (s_boundUbo != f->chunks[s_uboChunk].uboSet || memcmp(s_boundOff, s_uboOff, sizeof(s_uboOff))) {
        uint32_t offs[N_UBO];
        for (k = 0; k < N_UBO; k++)
            offs[k] = (uint32_t)s_uboOff[k];
        vkCmdBindDescriptorSets(f->cmd, VK_PIPELINE_BIND_POINT_GRAPHICS, s_plMain, 0, 1, &f->chunks[s_uboChunk].uboSet,
                                N_UBO, offs);
        s_boundUbo = f->chunks[s_uboChunk].uboSet;
        memcpy(s_boundOff, s_uboOff, sizeof(s_uboOff));
    }
    return 1;
}

static VkDescriptorSet allocSet(VkDescriptorSetLayout l)
{
    FRAME *f = frame();
    VkDescriptorSetAllocateInfo ai;
    VkDescriptorSet s = VK_NULL_HANDLE;
    memset(&ai, 0, sizeof(ai));
    ai.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_ALLOCATE_INFO;
    ai.descriptorSetCount = 1;
    ai.pSetLayouts = &l;
    for (;;) {
        if (f->curPool >= f->nPools) {
            VkDescriptorPoolCreateInfo pc;
            VkDescriptorPoolSize ps[2];
            VkDescriptorPool *n = (VkDescriptorPool *)realloc(f->pools, (size_t)(f->nPools + 1) * sizeof(*n));
            if (!n)
                return VK_NULL_HANDLE;
            f->pools = n;
            ps[0].type = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            ps[0].descriptorCount = 2048 * N_TEXB;
            ps[1].type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
            ps[1].descriptorCount = 256;
            memset(&pc, 0, sizeof(pc));
            pc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
            pc.maxSets = 2048;
            pc.poolSizeCount = 2;
            pc.pPoolSizes = ps;
            if (vkCreateDescriptorPool(s_dev, &pc, NULL, &f->pools[f->nPools]) != VK_SUCCESS)
                return VK_NULL_HANDLE;
            f->nPools++;
        }
        ai.descriptorPool = f->pools[f->curPool];
        if (vkAllocateDescriptorSets(s_dev, &ai, &s) == VK_SUCCESS)
            return s;
        f->curPool++;
    }
}

/* an image to be sampled: in the shader read layout (outside a rendering scope when it changes) */
static VkImageView readable(VKIMG *im)
{
    if (im->layout != VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL)
        layout(im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return im->view;
}

/* set 1: the stages' textures (2D or cube), the shadow maps, the water pass's images */
static int bindTextures(void)
{
    VkDescriptorImageInfo ii[N_TEXB];
    VkWriteDescriptorSet w;
    TEXBIND want[N_TEXB];
    int s, n = N_TEXB, changed = 0;
    VkCommandBuffer c;
    if (!s_texDirty && s_texSet)
        goto bind;
    s_texDirty = 0;
    for (s = 0; s < D8_STAGES; s++) {
        D8TEXTURE *t = g_d8.stageTex[s];
        VkSampler smp = stageSampler(s);
        want[s].v = t && !t->cube ? readable(&VT(t)->im) : s_dummy2d.view;
        want[s].s = smp;
        want[4 + s].v = t && t->cube ? readable(&VT(t)->im) : s_dummyCube.view;
        want[4 + s].s = smp;
    }
    want[8].v = s_sh.img && !g_d8.shPass ? readable(&s_sh) : s_dummyShadow.view;
    want[9].v = s_shs[0].img && !g_d8.shPass ? readable(&s_shs[0]) : s_dummyShadow.view;
    want[10].v = s_shs[1].img && !g_d8.shPass ? readable(&s_shs[1]) : s_dummyShadow.view;
    want[8].s = want[9].s = want[10].s = s_smpCmp;
    {                               /* (texture depth: the draw's depth map with its stage's sampler; else a dummy) */
        const D8TEXTURE *t = g_d8.tdOn && g_d8.cb.tdCtl[0] ? g_d8.stageTex[g_d8.cb.tdCtl[1] & 3] : NULL;
        want[11].v = t && t->depth ? readable(&VT(t->depth)->im) : s_dummy2d.view;
        want[11].s = t && t->depth ? want[g_d8.cb.tdCtl[1] & 3].s : s_smpLinear;
    }
    if (g_d8.waterOn) {
        want[12].v = s_wRefl ? readable(&VT(s_wRefl)->im) : s_dummy2d.view;
        want[13].v = readable(&s_wColor);
        want[14].v = readable(&s_wDepth);
        want[12].s = want[13].s = s_smpLinear;
        want[14].s = s_smpPoint;
    } else {                        /* (the water's images unused: dummies, so binding 15 is in the set) */
        want[12].v = want[13].v = want[14].v = s_dummy2d.view;
        want[12].s = want[13].s = want[14].s = s_smpLinear;
    }
    {                               /* (modern emissive texture: the stage's companion with its sampler; else a dummy) */
        const D8TEXTURE *t = g_d8.cb.emCtl[0] ? g_d8.stageTex[g_d8.cb.emCtl[1] & 3] : NULL;
        want[15].v = t && t->emit ? readable(&VT(t->emit)->im) : s_dummy2d.view;
        want[15].s = t && t->emit ? want[g_d8.cb.emCtl[1] & 3].s : s_smpLinear;
    }
    if (n != s_texCurN || memcmp(want, s_texCur, (size_t)n * sizeof(want[0])))
        changed = 1;
    if (changed || !s_texSet) {
        /* this frame's sets by their contents (a draw order alternates between a few texture sets) */
        unsigned long long hh = 1469598103934665603ull, word;
        unsigned slot;
        const unsigned char *pb = (const unsigned char *)want;
        size_t i;
        TEXSET *e = NULL;
        for (i = 0; i + 8 <= (size_t)n * sizeof(want[0]); i += 8) {
            memcpy(&word, pb + i, 8);
            hh = (hh ^ word) * 1099511628211ull;
        }
        hh ^= hh >> 29;
        for (slot = (unsigned)hh & (TEXSETS - 1), i = 0; i < 16; i++, slot = (slot + 1) & (TEXSETS - 1)) {
            e = &s_texSets[slot];
            if (e->frame != s_frameNo + 1)
                break;
            if (e->n == n && !memcmp(e->want, want, (size_t)n * sizeof(want[0])))
                goto found;
        }
        {
            VkDescriptorSet set = allocSet(s_dslTex);
            if (!set)
                return 0;
            for (s = 0; s < n; s++) {
                ii[s].sampler = want[s].s;
                ii[s].imageView = want[s].v;
                ii[s].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
            }
            memset(&w, 0, sizeof(w));
            w.sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
            w.dstSet = set;
            w.descriptorCount = (unsigned)n;
            w.descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
            w.pImageInfo = ii;
            vkUpdateDescriptorSets(s_dev, 1, &w, 0, NULL);
            s_st.sets++;
            if (i < 16) {           /* (a full probe run: not cached) */
                e->frame = s_frameNo + 1;
                e->n = n;
                memcpy(e->want, want, (size_t)n * sizeof(want[0]));
                e->set = set;
            }
            s_texSet = set;
            goto stored;
        }
    found:
        s_texSet = e->set;
    stored:
        memcpy(s_texCur, want, (size_t)n * sizeof(want[0]));
        s_texCurN = n;
    }
bind:
    c = cmd();
    if (s_boundTex != s_texSet) {
        vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, s_plMain, 1, 1, &s_texSet, 0, NULL);
        s_boundTex = s_texSet;
    }
    return 1;
}

static VkCompareOp compareOp(int f)
{
    return f >= 1 && f <= 8 ? (VkCompareOp)(f - 1) : VK_COMPARE_OP_LESS_OR_EQUAL;   /* (NEVER .. ALWAYS, same order) */
}

/* the dynamic states of the main pipelines, as last set in this command buffer (only the changes are recorded) */
typedef struct DYN {
    VkViewport vp;
    VkRect2D sc;
    float lineWidth, dbConst, dbSlope, blend;
    unsigned cull, ff, dbEnable, dtEnable, dwEnable, dcOp, stEnable, stPass, stCompare, stMask, stRef;
} DYN;
static DYN s_dyn;
/* (s_dynValid: 0 nothing known - a new command buffer, a post pass pipeline) */

static void dynApply(VkCommandBuffer c, const DYN *w)
{
    DYN *o = &s_dyn;
    int all = !s_dynValid;
    if (all || memcmp(&o->vp, &w->vp, sizeof(w->vp)))
        vkCmdSetViewport(c, 0, 1, &w->vp);
    if (all || memcmp(&o->sc, &w->sc, sizeof(w->sc)))
        vkCmdSetScissor(c, 0, 1, &w->sc);
    if (all || o->lineWidth != w->lineWidth)
        vkCmdSetLineWidth(c, w->lineWidth);
    if (all || o->cull != w->cull)
        vkCmdSetCullMode(c, (VkCullModeFlags)w->cull);
    if (all || o->ff != w->ff)
        vkCmdSetFrontFace(c, (VkFrontFace)w->ff);
    if (all || o->dbEnable != w->dbEnable)
        vkCmdSetDepthBiasEnable(c, w->dbEnable);
    if (all || o->dbConst != w->dbConst || o->dbSlope != w->dbSlope)
        vkCmdSetDepthBias(c, w->dbConst, 0.0f, w->dbSlope);
    if (all || o->dtEnable != w->dtEnable)
        vkCmdSetDepthTestEnable(c, w->dtEnable);
    if (all || o->dwEnable != w->dwEnable)
        vkCmdSetDepthWriteEnable(c, w->dwEnable);
    if (all || o->dcOp != w->dcOp)
        vkCmdSetDepthCompareOp(c, (VkCompareOp)w->dcOp);
    if (all || o->stEnable != w->stEnable)
        vkCmdSetStencilTestEnable(c, w->stEnable);
    if (all || o->stPass != w->stPass || o->stCompare != w->stCompare)
        vkCmdSetStencilOp(c, VK_STENCIL_FACE_FRONT_AND_BACK, VK_STENCIL_OP_KEEP, (VkStencilOp)w->stPass,
                          VK_STENCIL_OP_KEEP, (VkCompareOp)w->stCompare);
    if (all || o->stMask != w->stMask) {
        vkCmdSetStencilCompareMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, w->stMask);
        vkCmdSetStencilWriteMask(c, VK_STENCIL_FACE_FRONT_AND_BACK, w->stMask);
    }
    if (all || o->stRef != w->stRef)
        vkCmdSetStencilReference(c, VK_STENCIL_FACE_FRONT_AND_BACK, w->stRef);
    if (all || o->blend != w->blend) {
        float bc[4];
        bc[0] = bc[1] = bc[2] = bc[3] = w->blend;
        vkCmdSetBlendConstants(c, bc);
    }
    *o = *w;
    s_dynValid = 1;
}

/* the vertex buffers and the topology, recorded only when they change (s_dynValid covers them too) */
static VkBuffer s_vbCur[2];
static VkDeviceSize s_vbOffCur[2], s_vbStrideCur;

static void bindVertex(VkCommandBuffer c, int n, const VkBuffer *vb, const VkDeviceSize *vo, const VkDeviceSize *st)
{
    if (s_vbCount == n && s_vbCur[0] == vb[0] && s_vbOffCur[0] == vo[0] && s_vbStrideCur == st[0] &&
        (n < 2 || (s_vbCur[1] == vb[1] && s_vbOffCur[1] == vo[1])))
        return;
    vkCmdBindVertexBuffers2(c, 0, (unsigned)n, vb, vo, NULL, st);
    s_vbCount = n;
    s_vbCur[0] = vb[0];
    s_vbOffCur[0] = vo[0];
    s_vbStrideCur = st[0];
    if (n > 1) {
        s_vbCur[1] = vb[1];
        s_vbOffCur[1] = vo[1];
    }
}

static void setTopology(VkCommandBuffer c, VkPrimitiveTopology t)
{
    if (s_topoCur == (int)t)
        return;
    vkCmdSetPrimitiveTopology(c, t);
    s_topoCur = (int)t;
}

/* the viewport of the draws (flipped: Direct3D's clip space), the target's scissor; 0: an empty viewport */
static int dynViewport(DYN *d)
{
    VkViewport *v = &d->vp;
    if (g_d8.shPass && s_shCur >= 0) {      /* the casters: the whole map (as d8d3d11.c d11ShadowLayer) */
        v->x = 0.0f;
        v->y = (float)s_tgt.h;
        v->width = (float)s_tgt.w;
        v->height = -(float)s_tgt.h;
        v->minDepth = 0.0f;
        v->maxDepth = 1.0f;
    } else {
        if (!g_d8.vp.width || !g_d8.vp.height)
            return 0;
        v->x = (float)g_d8.vp.x;
        v->y = (float)(g_d8.vp.y + g_d8.vp.height);
        v->width = (float)g_d8.vp.width;
        v->height = -(float)g_d8.vp.height;
        v->minDepth = g_d8.vp.minZ;
        v->maxDepth = g_d8.vp.maxZ;
    }
    d->sc.offset.x = d->sc.offset.y = 0;
    d->sc.extent.width = (unsigned)s_tgt.w;
    d->sc.extent.height = (unsigned)s_tgt.h;
    return 1;
}

/* the depth / stencil part from s_depthD (the water pass: LESS_EQUAL, no writes, no stencil) */
static void dynDepth(DYN *d, int water)
{
    if (water) {
        d->dtEnable = VK_TRUE;
        d->dwEnable = VK_FALSE;
        d->dcOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        d->stEnable = VK_FALSE;
    } else {
        d->dtEnable = s_depthD.enable ? VK_TRUE : VK_FALSE;
        d->dwEnable = s_depthD.write ? VK_TRUE : VK_FALSE;
        d->dcOp = compareOp(s_depthD.func);
        d->stEnable = s_depthD.stencil ? VK_TRUE : VK_FALSE;
    }
    d->stPass = s_depthD.stencil == 1 ? VK_STENCIL_OP_REPLACE : VK_STENCIL_OP_KEEP;
    d->stCompare = s_depthD.stencil == 1 ? VK_COMPARE_OP_ALWAYS : VK_COMPARE_OP_EQUAL;
    d->stMask = 1;
    d->stRef = s_depthD.stencilRef;
}

/* everything a draw needs: the pipeline of the vertex kind (fvf 0: 2D) and topology class, the dynamic states, the
 * constants, the textures; 0: nothing is drawn */
static int prepare2(unsigned fvf, int lines);

static int prepare(unsigned fvf, int lines)
{
    double t0 = s_st.on > 0 ? nowMs() : 0.0;
    int r = prepare2(fvf, lines);
    if (s_st.on > 0)
        s_st.drawMs += nowMs() - t0;
    return r;
}

static PKEY s_lastKey;
static VkPipeline s_lastKeyPipe;

static int prepare2(unsigned fvf, int lines)
{
    PKEY k;
    VkPipeline p;
    VkCommandBuffer c;
    DYN d;
    int water = g_d8.waterOn && !g_d8.shPass && fvf;
    double t0 = s_st.on > 0 ? nowMs() : 0.0, t1;
    applyState();
    if (s_st.on > 0) {
        t1 = nowMs();
        s_st.applyMs += t1 - t0;
        t0 = t1;
    }
    if (fvf) {
        if (fvf != s_lastFvf) {
            s_lastFvf = fvf;
            g_d8.xfDirty = 1;       /* the material sources depend on the FVF */
        }
        if (d8fXformConstants())
            s_uboDirty |= 1u << UB_XFORM;
    }
    if (s_st.on > 0) {
        t1 = nowMs();
        s_st.xfMs += t1 - t0;
        t0 = t1;
    }
    memset(&k, 0, sizeof(k));
    k.fvf = fvf;
    k.lines = (unsigned char)lines;
    if (g_d8.shPass) {
        k.kind = PK_SHADOW;
        k.tgt = TG_SHADOW;
        k.samples = 1;
    } else {
        k.kind = water ? PK_WATER : PK_MAIN;
        k.tgt = g_d8.offTarget ? TG_RT : TG_FRAME;
        k.samples = (unsigned char)(g_d8.offTarget ? 1 : g_d8.samples);
        k.spec = (unsigned char)((s_plOn && s_plReady ? 1 : 0) | (g_modern.shadows == SHADOWS_REALTIME ? 2 : 0) |
                                 (g_d8.tdOn ? 4 : 0));
        k.wire = (unsigned char)s_rasterD.wire;
        if (water) {                /* the water pass: (ONE, SRCALPHA), the alpha kept */
            k.blend = 1;
            k.src = D8B_ONE;
            k.dst = D8B_SRC_ALPHA;
            k.srcA = D8B_ZERO;
            k.dstA = D8B_ONE;
            k.mask = 0xf;
        } else {
            k.blend = (unsigned char)s_blendD.enable;
            k.src = (unsigned char)s_blendD.src;
            k.dst = (unsigned char)s_blendD.dst;
            k.srcA = (unsigned char)s_blendD.srcA;
            k.dstA = (unsigned char)s_blendD.dstA;
            k.mask = (unsigned char)s_blendD.writeMask;
        }
    }
    if (s_lastKeyPipe && !memcmp(&k, &s_lastKey, sizeof(k))) {
        p = s_lastKeyPipe;
    } else {
        p = pipeline(&k);
        s_lastKey = k;
        s_lastKeyPipe = p;
    }
    if (!p)
        return 0;
    memset(&d, 0, sizeof(d));
    if (!dynViewport(&d))
        return 0;
    if (s_st.on > 0)
        t0 = nowMs();
    if (!g_d8.shPass && !bindTextures())    /* (the casters have no fragment stage: no textures) */
        return 0;
    if (s_st.on > 0) {
        t1 = nowMs();
        s_st.texMs += t1 - t0;
        t0 = t1;
    }
    beginRender();
    c = cmd();
    if (!bindUbos())
        return 0;
    if (s_st.on > 0)
        s_st.uboMs += nowMs() - t0;
    if (p != s_curPipe) {
        vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
        s_curPipe = p;
        s_st.pipes++;
    }
    /* Direct3D 11's lines with MultisampleEnable (the frame's MSAA): quadrilaterals 1.4 pixels wide */
    d.lineWidth = s_wideLines && k.samples > 1 ? 1.4f : 1.0f;
    if (g_d8.shPass) {              /* the casters: no culling, slope scaled bias 2, depth LESS_EQUAL written */
        d.cull = VK_CULL_MODE_NONE;
        d.ff = VK_FRONT_FACE_CLOCKWISE;
        d.dbEnable = VK_TRUE;
        d.dbConst = 0.0f;
        d.dbSlope = 2.0f;
        d.dtEnable = d.dwEnable = VK_TRUE;
        d.dcOp = VK_COMPARE_OP_LESS_OR_EQUAL;
        d.stEnable = VK_FALSE;
        d.stPass = VK_STENCIL_OP_KEEP;
        d.stCompare = VK_COMPARE_OP_ALWAYS;
    } else {
        d.cull = s_rasterD.cull == 2 ? VK_CULL_MODE_FRONT_BIT : s_rasterD.cull == 3 ? VK_CULL_MODE_BACK_BIT
                                                                                  : VK_CULL_MODE_NONE;
        d.ff = s_rasterD.frontCcw ? VK_FRONT_FACE_COUNTER_CLOCKWISE : VK_FRONT_FACE_CLOCKWISE;
        d.dbEnable = s_rasterD.depthBias || s_rasterD.slopeBias != 0.0f ? VK_TRUE : VK_FALSE;
        d.dbConst = (float)s_rasterD.depthBias;
        d.dbSlope = s_rasterD.slopeBias;
        dynDepth(&d, water);
        d.blend = water ? 0.0f : s_blendD.factor;
    }
    dynApply(c, &d);
    s_st.draws++;
    return 1;
}

/* the depth / stencil states again after stencilMode (inside the scope) */
static void restencil(void)
{
    DYN d = s_dyn;
    dynDepth(&d, 0);
    dynApply(cmd(), &d);
}

static VkPrimitiveTopology topology(int primitive, int primCount, unsigned *vertices)
{
    switch (primitive) {
    case D8PT_LINELIST:
        *vertices = (unsigned)primCount * 2;
        return VK_PRIMITIVE_TOPOLOGY_LINE_LIST;
    case D8PT_TRIANGLESTRIP:
        *vertices = (unsigned)primCount + 2;
        return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP;
    case D8PT_TRIANGLEFAN:          /* drawn through the fan index list */
        *vertices = (unsigned)primCount + 2;
        return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
    }
    *vertices = (unsigned)primCount * 3;
    return VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST;
}

/* ---- the backend: the device ---- */

static VKAPI_ATTR VkBool32 VKAPI_CALL debugCb(VkDebugUtilsMessageSeverityFlagBitsEXT sev,
                                              VkDebugUtilsMessageTypeFlagsEXT type,
                                              const VkDebugUtilsMessengerCallbackDataEXT *d, void *user)
{
    static int n;
    (void)type, (void)user;
    if (n < 400 && ((sev & (VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT)) ||
                    (d && d->pMessage && strstr(d->pMessage, "not been destroyed")))) {    /* (the leaks one by one) */
        n++;
        logMsg("vulkan validation: %s", d && d->pMessage ? d->pMessage : "?");
    }
    return VK_FALSE;
}

static int makeInstance(void)
{
    VkApplicationInfo app;
    VkInstanceCreateInfo ci;
    const char *ext[8], *layer = "VK_LAYER_KHRONOS_validation";
    int n = vkpInstanceExtensions(ext, 6), validation = 0;
    unsigned api = 0;
    if (vkEnumerateInstanceVersion)
        vkEnumerateInstanceVersion(&api);
    if (api < VK_API_VERSION_1_3) {
        logMsg("vulkan: the loader offers Vulkan %u.%u; 1.3 is needed", VK_API_VERSION_MAJOR(api),
               VK_API_VERSION_MINOR(api));
        return 0;
    }
    if (envOn("RCCARSRE_VKVALIDATION") || g_modern.vkValidation) {    /* ([Vulkan] Validation=1, 2026-11-17) */
        unsigned nl = 0, i;
        VkLayerProperties *lp;
        vkEnumerateInstanceLayerProperties(&nl, NULL);
        lp = (VkLayerProperties *)calloc(nl ? nl : 1, sizeof(*lp));
        if (lp && nl)
            vkEnumerateInstanceLayerProperties(&nl, lp);
        for (i = 0; lp && i < nl; i++)
            if (!strcmp(lp[i].layerName, layer))
                validation = 1;
        free(lp);
        logMsg("vulkan: RCCARSRE_VKVALIDATION: the validation layer %s", validation ? "is on" : "is not installed");
        if (validation)
            ext[n++] = VK_EXT_DEBUG_UTILS_EXTENSION_NAME;
    }
    memset(&app, 0, sizeof(app));
    app.sType = VK_STRUCTURE_TYPE_APPLICATION_INFO;
    app.pApplicationName = "RcCarsRe";
    app.pEngineName = "RcCarsRe d3d8emu";
    app.apiVersion = VK_API_VERSION_1_3;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO;
    ci.pApplicationInfo = &app;
    ci.enabledExtensionCount = (unsigned)n;
    ci.ppEnabledExtensionNames = ext;
    if (validation) {
        ci.enabledLayerCount = 1;
        ci.ppEnabledLayerNames = &layer;
    }
    if (!vkCheck(vkCreateInstance(&ci, NULL, &s_inst), "vkCreateInstance"))
        return 0;
    volkLoadInstance(s_inst);
    if (validation && vkCreateDebugUtilsMessengerEXT) {
        VkDebugUtilsMessengerCreateInfoEXT di;
        memset(&di, 0, sizeof(di));
        di.sType = VK_STRUCTURE_TYPE_DEBUG_UTILS_MESSENGER_CREATE_INFO_EXT;
        di.messageSeverity = VK_DEBUG_UTILS_MESSAGE_SEVERITY_WARNING_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_SEVERITY_ERROR_BIT_EXT |
                             VK_DEBUG_UTILS_MESSAGE_SEVERITY_INFO_BIT_EXT;
        di.messageType = VK_DEBUG_UTILS_MESSAGE_TYPE_GENERAL_BIT_EXT | VK_DEBUG_UTILS_MESSAGE_TYPE_VALIDATION_BIT_EXT |
                         VK_DEBUG_UTILS_MESSAGE_TYPE_PERFORMANCE_BIT_EXT;
        di.pfnUserCallback = debugCb;
        vkCreateDebugUtilsMessengerEXT(s_inst, &di, NULL, &s_dbg);
    }
    return 1;
}

/* a 1.3 device with a graphics queue that presents to the surface; discrete GPUs first */
static int pickDevice(void)
{
    VkPhysicalDevice list[16];
    unsigned n = 16, i, best = 0xffffffffu, bestQ = 0;
    int bestScore = -1;
    if (vkEnumeratePhysicalDevices(s_inst, &n, list) < 0 || !n)
        return 0;
    for (i = 0; i < n; i++) {
        VkPhysicalDeviceProperties p;
        VkPhysicalDeviceVulkan13Features f13;
        VkPhysicalDeviceFeatures2 f2;
        VkQueueFamilyProperties q[16];
        unsigned nq = 16, k;
        int score;
        vkGetPhysicalDeviceProperties(list[i], &p);
        if (p.apiVersion < VK_API_VERSION_1_3)
            continue;
        memset(&f13, 0, sizeof(f13));
        f13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
        memset(&f2, 0, sizeof(f2));
        f2.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
        f2.pNext = &f13;
        vkGetPhysicalDeviceFeatures2(list[i], &f2);
        if (!f13.dynamicRendering)
            continue;
        vkGetPhysicalDeviceQueueFamilyProperties(list[i], &nq, q);
        for (k = 0; k < nq; k++) {
            VkBool32 present = VK_FALSE;
            if (!(q[k].queueFlags & VK_QUEUE_GRAPHICS_BIT))
                continue;
            vkGetPhysicalDeviceSurfaceSupportKHR(list[i], k, s_surface, &present);
            if (present)
                break;
        }
        if (k == nq)
            continue;
        score = p.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
                : p.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2 : 1;
        if (g_modern.vkDevice[0]) {         /* [Vulkan] Device=<part of the name> (2026-11-17): that GPU first */
            char nm[sizeof(p.deviceName)], want[sizeof(g_modern.vkDevice)];
            unsigned c;
            for (c = 0; c + 1 < sizeof(nm) && p.deviceName[c]; c++)
                nm[c] = (char)tolower((unsigned char)p.deviceName[c]);
            nm[c] = 0;
            for (c = 0; c + 1 < sizeof(want) && g_modern.vkDevice[c]; c++)
                want[c] = (char)tolower((unsigned char)g_modern.vkDevice[c]);
            want[c] = 0;
            if (strstr(nm, want))
                score += 10;
        }
        logMsg("vulkan: GPU %u '%s' (type %d)", i, p.deviceName, (int)p.deviceType);
        if (score > bestScore) {
            bestScore = score;
            best = i;
            bestQ = k;
        }
    }
    if (best == 0xffffffffu)
        return 0;
    s_phys = list[best];
    s_qfam = bestQ;
    vkGetPhysicalDeviceProperties(s_phys, &s_props);
    return 1;
}

static int makeDevice(void)
{
    VkDeviceCreateInfo ci;
    VkDeviceQueueCreateInfo qi;
    VkPhysicalDeviceFeatures2 have, want;
    VkPhysicalDeviceVulkan12Features h12, w12;
    VkPhysicalDeviceVulkan13Features h13, w13;
    const char *ext = VK_KHR_SWAPCHAIN_EXTENSION_NAME;
    float prio = 1.0f;
    memset(&h13, 0, sizeof(h13));
    h13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    memset(&h12, 0, sizeof(h12));
    h12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    h12.pNext = &h13;
    memset(&have, 0, sizeof(have));
    have.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    have.pNext = &h12;
    vkGetPhysicalDeviceFeatures2(s_phys, &have);
    memset(&w13, 0, sizeof(w13));
    w13.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_3_FEATURES;
    w13.dynamicRendering = VK_TRUE;
    /* (glslang turns the fragment shaders' discard into OpDemoteToHelperInvocation for SPIR-V 1.6: the feature is
     * core and required in Vulkan 1.3; the validation layer reported it missing, 2026-11-17) */
    w13.shaderDemoteToHelperInvocation = h13.shaderDemoteToHelperInvocation;
    memset(&w12, 0, sizeof(w12));
    w12.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_VULKAN_1_2_FEATURES;
    w12.pNext = &w13;
    w12.samplerMirrorClampToEdge = h12.samplerMirrorClampToEdge;
    s_mirrorOnce = h12.samplerMirrorClampToEdge != 0;
    memset(&want, 0, sizeof(want));
    want.sType = VK_STRUCTURE_TYPE_PHYSICAL_DEVICE_FEATURES_2;
    want.pNext = &w12;
    want.features.samplerAnisotropy = have.features.samplerAnisotropy;
    want.features.fillModeNonSolid = have.features.fillModeNonSolid;
    want.features.depthClamp = have.features.depthClamp;
    want.features.shaderClipDistance = have.features.shaderClipDistance;
    want.features.wideLines = have.features.wideLines;
    s_aniso = have.features.samplerAnisotropy != 0;
    s_wideLines = have.features.wideLines != 0;
    if (!have.features.shaderClipDistance)
        logMsg("vulkan: no shaderClipDistance: the reflections' clip plane is off");
    memset(&qi, 0, sizeof(qi));
    qi.sType = VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO;
    qi.queueFamilyIndex = s_qfam;
    qi.queueCount = 1;
    qi.pQueuePriorities = &prio;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO;
    ci.pNext = &want;
    ci.queueCreateInfoCount = 1;
    ci.pQueueCreateInfos = &qi;
    ci.enabledExtensionCount = 1;
    ci.ppEnabledExtensionNames = &ext;
    if (!vkCheck(vkCreateDevice(s_phys, &ci, NULL, &s_dev), "vkCreateDevice"))
        return 0;
    volkLoadDevice(s_dev);
    vkGetDeviceQueue(s_dev, s_qfam, 0, &s_queue);
    return 1;
}

static int formatHas(VkFormat f, VkFormatFeatureFlags want)
{
    VkFormatProperties p;
    vkGetPhysicalDeviceFormatProperties(s_phys, f, &p);
    return (p.optimalTilingFeatures & want) == want;
}

/* ---- the swapchain ---- */

static void swapDestroy(void)
{
    unsigned i;
    for (i = 0; i < s_nSwap; i++) {
        if (s_swapDone[i])
            vkDestroySemaphore(s_dev, s_swapDone[i], NULL);
        s_swapDone[i] = VK_NULL_HANDLE;
    }
    s_nSwap = 0;
    if (s_swap)
        vkDestroySwapchainKHR(s_dev, s_swap, NULL);
    s_swap = VK_NULL_HANDLE;
}

/* the swapchain of the window's size now (none while it is minimised): FIFO with VSync, else MAILBOX / IMMEDIATE */
static int swapCreate(void)
{
    VkSurfaceCapabilitiesKHR caps;
    VkSurfaceFormatKHR fmts[64];
    VkPresentModeKHR modes[16];
    VkSwapchainCreateInfoKHR ci;
    VkSemaphoreCreateInfo si;
    VkSwapchainKHR old = s_swap;
    unsigned nf = 64, nm = 16, i, count;
    int w, h;
    if (vkGetPhysicalDeviceSurfaceCapabilitiesKHR(s_phys, s_surface, &caps) != VK_SUCCESS)
        return 0;
    vkpClientSize(s_hwnd, &w, &h);
    if (caps.currentExtent.width != 0xffffffffu) {
        w = (int)caps.currentExtent.width;
        h = (int)caps.currentExtent.height;
    }
    if (w <= 0 || h <= 0) {         /* (minimised: no swapchain until the window comes back) */
        if (old) {
            vkDeviceWaitIdle(s_dev);
            swapDestroy();
        }
        s_swapExt.width = s_swapExt.height = 0;
        return 1;
    }
    if ((unsigned)w < caps.minImageExtent.width) w = (int)caps.minImageExtent.width;
    if ((unsigned)h < caps.minImageExtent.height) h = (int)caps.minImageExtent.height;
    if ((unsigned)w > caps.maxImageExtent.width) w = (int)caps.maxImageExtent.width;
    if ((unsigned)h > caps.maxImageExtent.height) h = (int)caps.maxImageExtent.height;
    vkGetPhysicalDeviceSurfaceFormatsKHR(s_phys, s_surface, &nf, fmts);
    s_swapFmt = nf ? fmts[0].format : VK_FORMAT_B8G8R8A8_UNORM;
    for (i = 0; i < nf; i++)
        if (fmts[i].format == VK_FORMAT_B8G8R8A8_UNORM) {
            s_swapFmt = fmts[i].format;
            break;
        }
    vkGetPhysicalDeviceSurfacePresentModesKHR(s_phys, s_surface, &nm, modes);
    s_swapMode = VK_PRESENT_MODE_FIFO_KHR;
    if (g_modern.vkPresent != VKPRESENT_AUTO) {  /* [Vulkan] PresentMode (2026-11-17); FIFO when it is missing */
        VkPresentModeKHR w = g_modern.vkPresent == VKPRESENT_MAILBOX ? VK_PRESENT_MODE_MAILBOX_KHR
                             : g_modern.vkPresent == VKPRESENT_IMMEDIATE ? VK_PRESENT_MODE_IMMEDIATE_KHR
                             : VK_PRESENT_MODE_FIFO_KHR;
        for (i = 0; i < nm; i++)
            if (modes[i] == w)
                s_swapMode = w;
    } else if (!g_d8.vsync) {
        for (i = 0; i < nm; i++)
            if (modes[i] == VK_PRESENT_MODE_MAILBOX_KHR)
                s_swapMode = VK_PRESENT_MODE_MAILBOX_KHR;
        if (s_swapMode == VK_PRESENT_MODE_FIFO_KHR)
            for (i = 0; i < nm; i++)
                if (modes[i] == VK_PRESENT_MODE_IMMEDIATE_KHR)
                    s_swapMode = VK_PRESENT_MODE_IMMEDIATE_KHR;
    }
    count = caps.minImageCount + 1;
    if (count < 3 && s_swapMode == VK_PRESENT_MODE_MAILBOX_KHR)
        count = 3;
    if (caps.maxImageCount && count > caps.maxImageCount)
        count = caps.maxImageCount;
    if (count > MAX_SWAP)
        count = MAX_SWAP;
    memset(&ci, 0, sizeof(ci));
    ci.sType = VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR;
    ci.surface = s_surface;
    ci.minImageCount = count;
    ci.imageFormat = s_swapFmt;
    ci.imageColorSpace = VK_COLOR_SPACE_SRGB_NONLINEAR_KHR;
    ci.imageExtent.width = (unsigned)w;
    ci.imageExtent.height = (unsigned)h;
    ci.imageArrayLayers = 1;
    ci.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
    ci.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
    ci.preTransform = caps.currentTransform;
    ci.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR)
                            ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR
                            : (VkCompositeAlphaFlagBitsKHR)(caps.supportedCompositeAlpha & -(int)caps.supportedCompositeAlpha);
    ci.presentMode = s_swapMode;
    ci.clipped = VK_TRUE;
    ci.oldSwapchain = old;
    if (old)
        vkDeviceWaitIdle(s_dev);
    if (!vkCheck(vkCreateSwapchainKHR(s_dev, &ci, NULL, &s_swap), "vkCreateSwapchainKHR")) {
        s_swap = old;
        return 0;
    }
    if (old) {
        for (i = 0; i < s_nSwap; i++)
            if (s_swapDone[i])
                vkDestroySemaphore(s_dev, s_swapDone[i], NULL);
        vkDestroySwapchainKHR(s_dev, old, NULL);
    }
    s_nSwap = MAX_SWAP;
    vkGetSwapchainImagesKHR(s_dev, s_swap, &s_nSwap, s_swapImg);
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (i = 0; i < s_nSwap; i++)
        vkCreateSemaphore(s_dev, &si, NULL, &s_swapDone[i]);
    s_swapExt = ci.imageExtent;
    s_swapVsync = g_d8.vsync;
    s_swapDirty = 0;
    logMsg("vulkan: swapchain %ux%u, %u images, %s", s_swapExt.width, s_swapExt.height, s_nSwap,
           s_swapMode == VK_PRESENT_MODE_FIFO_KHR ? "FIFO (VSync)"
           : s_swapMode == VK_PRESENT_MODE_MAILBOX_KHR ? "MAILBOX" : "IMMEDIATE");
    return 1;
}

/* ---- the frame's images ---- */

static int makeTargets(int w, int h)
{
    VkImageUsageFlags att = VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    if (!createImage(&s_final, VK_FORMAT_B8G8R8A8_UNORM, w, h, 1, 1, 1,
                     att | VK_IMAGE_USAGE_TRANSFER_DST_BIT | VK_IMAGE_USAGE_SAMPLED_BIT, 0))
        return 0;
    if ((g_d8.samples > 1 || s_fxaa) &&
        !createImage(&s_scene, VK_FORMAT_B8G8R8A8_UNORM, w, h, 1, 1, g_d8.samples,
                     att | (s_fxaa ? VK_IMAGE_USAGE_SAMPLED_BIT : 0), 0))
        return 0;
    if (!createImage(&s_depth, s_depthFmt, w, h, 1, 1, g_d8.samples,
                     VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT, 0))
        return 0;
    memset(&s_frameTgt, 0, sizeof(s_frameTgt));
    s_frameTgt.color = s_scene.img ? &s_scene : &s_final;
    s_frameTgt.colorView = s_frameTgt.color->aview;
    s_frameTgt.depth = &s_depth;
    s_frameTgt.depthView = s_depth.aview;
    s_frameTgt.w = w;
    s_frameTgt.h = h;
    s_frameTgt.kind = TG_FRAME;
    s_tgt = s_frameTgt;
    return 1;
}

/* a texture from rows (layers x mips levels, BGRA, pitch w x 4) through a staging buffer */
static int upload(VKIMG *im, int w, int h, int mips, int layers, const unsigned char *const *levels)
{
    VkDeviceSize total = 0, off = 0;
    VkBufferImageCopy rg[6 * 16];
    VkBuffer buf;
    unsigned char *dst;
    int f, i, n = 0, lw, lh;
    for (f = 0; f < layers; f++)
        for (i = 0, lw = w, lh = h; i < mips; i++) {
            total += (VkDeviceSize)lw * (VkDeviceSize)lh * 4;
            lw = lw > 1 ? lw >> 1 : 1;
            lh = lh > 1 ? lh >> 1 : 1;
        }
    if (!staging(total, &buf, &dst))
        return 0;
    for (f = 0; f < layers; f++)
        for (i = 0, lw = w, lh = h; i < mips; i++) {
            VkDeviceSize sz = (VkDeviceSize)lw * (VkDeviceSize)lh * 4;
            memcpy(dst + off, levels[f * mips + i], (size_t)sz);
            memset(&rg[n], 0, sizeof(rg[n]));
            rg[n].bufferOffset = off;
            rg[n].imageSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
            rg[n].imageSubresource.mipLevel = (unsigned)i;
            rg[n].imageSubresource.baseArrayLayer = (unsigned)f;
            rg[n].imageSubresource.layerCount = 1;
            rg[n].imageExtent.width = (unsigned)lw;
            rg[n].imageExtent.height = (unsigned)lh;
            rg[n].imageExtent.depth = 1;
            n++;
            off += sz;
            lw = lw > 1 ? lw >> 1 : 1;
            lh = lh > 1 ? lh >> 1 : 1;
        }
    layout(im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    vkCmdCopyBufferToImage(cmd(), buf, im->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, (unsigned)n, rg);
    layout(im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    maybeFlushStaging();
    return 1;
}

static int makeDummies(void)
{
    static const unsigned char zero[4 * 4] = {0};
    const unsigned char *faces[6] = {zero, zero, zero, zero, zero, zero};
    VkClearDepthStencilValue one = {1.0f, 0};
    VkImageSubresourceRange r;
    if (!createImage(&s_dummy2d, VK_FORMAT_B8G8R8A8_UNORM, 1, 1, 1, 1, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0) ||
        !createImage(&s_dummyCube, VK_FORMAT_B8G8R8A8_UNORM, 1, 1, 1, 6, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 1) ||
        !createImage(&s_dummyShadow, VK_FORMAT_D32_SFLOAT, 1, 1, 1, 1, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0))
        return 0;
    if (!upload(&s_dummy2d, 1, 1, 1, 1, faces) || !upload(&s_dummyCube, 1, 1, 1, 6, faces))
        return 0;
    layout(&s_dummyShadow, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    memset(&r, 0, sizeof(r));
    r.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
    r.levelCount = r.layerCount = 1;
    vkCmdClearDepthStencilImage(cmd(), s_dummyShadow.img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, &one, 1, &r);
    layout(&s_dummyShadow, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    return 1;
}

static int makeStaticBuffers(void)
{
    unsigned short *idx;
    int i;
    if (!createBuffer(64, VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &s_zeroBuf, &s_zeroMem))
        return 0;
    memset(s_zeroMem.map, 0, 64);
    if (!createBuffer(FAN_MAX * 3 * sizeof(unsigned short), VK_BUFFER_USAGE_INDEX_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &s_fanBuf, &s_fanMem))
        return 0;
    idx = (unsigned short *)s_fanMem.map;
    for (i = 0; i < FAN_MAX; i++) {     /* 0, i, i + 1: triangle fans from buffers */
        idx[i * 3] = 0;
        idx[i * 3 + 1] = (unsigned short)(i + 1);
        idx[i * 3 + 2] = (unsigned short)(i + 2);
    }
    return 1;
}

static int makeLayouts(void)
{
    VkDescriptorSetLayoutBinding b[N_TEXB];
    VkDescriptorSetLayoutCreateInfo li;
    VkPipelineLayoutCreateInfo pl;
    VkDescriptorSetLayout sets[2];
    VkDescriptorPoolCreateInfo pc;
    VkDescriptorPoolSize ps;
    VkPipelineCacheCreateInfo cc;
    int i;
    memset(b, 0, sizeof(b));
    for (i = 0; i < N_UBO; i++) {
        b[i].binding = (unsigned)i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_VERTEX_BIT | VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    memset(&li, 0, sizeof(li));
    li.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_SET_LAYOUT_CREATE_INFO;
    li.bindingCount = N_UBO;
    li.pBindings = b;
    if (vkCreateDescriptorSetLayout(s_dev, &li, NULL, &s_dslUbo) != VK_SUCCESS)
        return 0;
    memset(b, 0, sizeof(b));
    for (i = 0; i < N_TEXB; i++) {
        b[i].binding = (unsigned)i;
        b[i].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
        b[i].descriptorCount = 1;
        b[i].stageFlags = VK_SHADER_STAGE_FRAGMENT_BIT;
    }
    li.bindingCount = N_TEXB;
    if (vkCreateDescriptorSetLayout(s_dev, &li, NULL, &s_dslTex) != VK_SUCCESS)
        return 0;
    b[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    li.bindingCount = 4;
    if (vkCreateDescriptorSetLayout(s_dev, &li, NULL, &s_dslPost) != VK_SUCCESS)
        return 0;
    sets[0] = s_dslUbo;
    sets[1] = s_dslTex;
    memset(&pl, 0, sizeof(pl));
    pl.sType = VK_STRUCTURE_TYPE_PIPELINE_LAYOUT_CREATE_INFO;
    pl.setLayoutCount = 2;
    pl.pSetLayouts = sets;
    if (vkCreatePipelineLayout(s_dev, &pl, NULL, &s_plMain) != VK_SUCCESS)
        return 0;
    pl.setLayoutCount = 1;
    pl.pSetLayouts = &s_dslPost;
    if (vkCreatePipelineLayout(s_dev, &pl, NULL, &s_plPost) != VK_SUCCESS)
        return 0;
    ps.type = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    ps.descriptorCount = 256 * N_UBO;
    memset(&pc, 0, sizeof(pc));
    pc.sType = VK_STRUCTURE_TYPE_DESCRIPTOR_POOL_CREATE_INFO;
    pc.maxSets = 256;
    pc.poolSizeCount = 1;
    pc.pPoolSizes = &ps;
    if (vkCreateDescriptorPool(s_dev, &pc, NULL, &s_chunkPool) != VK_SUCCESS)
        return 0;
    memset(&cc, 0, sizeof(cc));
    cc.sType = VK_STRUCTURE_TYPE_PIPELINE_CACHE_CREATE_INFO;
    vkCreatePipelineCache(s_dev, &cc, NULL, &s_pcache);
#define SM(var, arr) if (!(var = shaderModule(arr, sizeof(arr)))) return 0
    SM(s_smVs2d, vk_vs2d);
    SM(s_smVs3d, vk_vs3d);
    SM(s_smPs, vk_ps);
    SM(s_smWater, vk_water);
    SM(s_smWaterMs, vk_waterms);
    SM(s_smFs, vk_fs);
    SM(s_smFxaa, vk_fxaa);
    SM(s_smAo, vk_ao);
    SM(s_smAoMs, vk_aoms);
    SM(s_smPf, vk_postfx);
#undef SM
    s_smpPoint = simpleSampler(0, 0);
    s_smpLinear = simpleSampler(1, 0);
    s_smpCmp = simpleSampler(1, 1);
    return s_smpPoint && s_smpLinear && s_smpCmp;
}

static void vkTerm(void);

static int vkInit(HWND hwnd, int width, int height, int vsync)    /* (HWND: d3d8emu.h's window handle type) */
{
    VkCommandPoolCreateInfo cp;
    VkCommandBufferAllocateInfo ca;
    VkFenceCreateInfo fi;
    VkSemaphoreCreateInfo si;
    VkSampleCountFlags counts;
    VkResult r;
    int i, want = 1;
    s_hwnd = hwnd;
    if ((r = volkInitialize()) != VK_SUCCESS) {
        logMsg("vulkan: no Vulkan loader (vulkan-1.dll) on this system");
        return 0;
    }
    if (!makeInstance())
        goto fail;
    if (!vkCheck(vkpCreateSurface(s_inst, hwnd, &s_surface), "the window's surface"))
        goto fail;
    if (!pickDevice()) {
        logMsg("vulkan: no Vulkan 1.3 device with dynamic rendering that presents to the window");
        goto fail;
    }
    if (!makeDevice())
        goto fail;
    vkmInit(s_phys, s_dev);
    g_d8.width = width;
    g_d8.height = height;
    g_d8.vsync = vsync;
    /* the depth format: D24S8 as the Direct3D 11 backend, else D32S8 (AMD has no D24S8) */
    s_depthFmt = VK_FORMAT_D24_UNORM_S8_UINT;
    if (!formatHas(s_depthFmt, VK_FORMAT_FEATURE_DEPTH_STENCIL_ATTACHMENT_BIT))
        s_depthFmt = VK_FORMAT_D32_SFLOAT_S8_UINT;
    s_depthSampled = formatHas(s_depthFmt, VK_FORMAT_FEATURE_SAMPLED_IMAGE_BIT);
    /* the anti-aliasing of RcCarsRe.ini (as d8d3d11.c aaMode: fewer samples when the device has not got them) */
    s_fxaa = g_modern.antiAlias == AA_FXAA;
    want = g_modern.antiAlias == AA_MSAA4 ? 4 : g_modern.antiAlias == AA_MSAA2 ? 2 : 1;
    counts = s_props.limits.framebufferColorSampleCounts & s_props.limits.framebufferDepthSampleCounts &
             s_props.limits.framebufferStencilSampleCounts;
    while (want > 1 && !(counts & (VkSampleCountFlags)want))
        want >>= 1;
    g_d8.samples = want;
    memset(&cp, 0, sizeof(cp));
    cp.sType = VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO;
    cp.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
    cp.queueFamilyIndex = s_qfam;
    if (!vkCheck(vkCreateCommandPool(s_dev, &cp, NULL, &s_cmdPool), "vkCreateCommandPool"))
        goto fail;
    memset(&fi, 0, sizeof(fi));
    fi.sType = VK_STRUCTURE_TYPE_FENCE_CREATE_INFO;
    fi.flags = VK_FENCE_CREATE_SIGNALED_BIT;
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO;
    for (i = 0; i < FRAMES; i++) {
        memset(&ca, 0, sizeof(ca));
        ca.sType = VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO;
        ca.commandPool = s_cmdPool;
        ca.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
        ca.commandBufferCount = 1;
        if (vkAllocateCommandBuffers(s_dev, &ca, &s_fr[i].cmd) != VK_SUCCESS ||
            vkCreateFence(s_dev, &fi, NULL, &s_fr[i].fence) != VK_SUCCESS ||
            vkCreateSemaphore(s_dev, &si, NULL, &s_fr[i].acquire) != VK_SUCCESS)
            goto fail;
        s_fr[i].curChunk = -1;
    }
    if (!makeLayouts() || !makeStaticBuffers() || !makeDummies() || !makeTargets(width, height)) {
        logErr("vulkan: the device's resources could not be made");
        goto fail;
    }
    if (!swapCreate())
        goto fail;
    {   /* rebuild only, a test aid (default off): RCCARSRE_VKFAIL=1 fails here, after the swapchain, so the fallback
         * to Direct3D 11 on the same window can be checked */
        if (envOn("RCCARSRE_VKFAIL")) {
            logMsg("vulkan: RCCARSRE_VKFAIL: failing on purpose");
            goto fail;
        }
    }
    s_plReady = g_modern.pointLights || g_modern.weather;  /* (PointLights=1 or the Night weather: the lit variant, as
                                                        * d8d3d11.c pointLightsInit) */
    s_plOn = g_modern.pointLights != 0;
    memset(&s_pl, 0, sizeof(s_pl));
    memset(&g_d8.plDraw, 0, sizeof(g_d8.plDraw));
    d8fDefaults();
    {
        char drv[64];
        snprintf(drv, sizeof(drv), "%u.%u.%u", VK_API_VERSION_MAJOR(s_props.driverVersion),
                  VK_API_VERSION_MINOR(s_props.driverVersion), VK_API_VERSION_PATCH(s_props.driverVersion));
        drv[sizeof(drv) - 1] = 0;
        logMsg("d3d8emu: Vulkan device %s (API %u.%u, driver %s), %ix%i, anti-aliasing %s, depth %s", s_props.deviceName,
               VK_API_VERSION_MAJOR(s_props.apiVersion), VK_API_VERSION_MINOR(s_props.apiVersion), drv, width, height,
               s_fxaa ? "FXAA" : g_d8.samples == 4 ? "MSAA 4x" : g_d8.samples == 2 ? "MSAA 2x" : "off",
               s_depthFmt == VK_FORMAT_D24_UNORM_S8_UINT ? "D24S8" : "D32S8");
    }
    return 1;
fail:
    vkTerm();
    return 0;
}

static void freeFrameRes(FRAME *f)
{
    int i;
    runDeletions(f);
    free(f->del);
    for (i = 0; i < f->nChunks; i++) {
        vkDestroyBuffer(s_dev, f->chunks[i].buf, NULL);
        vkmFree(&f->chunks[i].mem);
    }
    free(f->chunks);
    for (i = 0; i < f->nPools; i++)
        vkDestroyDescriptorPool(s_dev, f->pools[i], NULL);
    free(f->pools);
    if (f->fence)
        vkDestroyFence(s_dev, f->fence, NULL);
    if (f->acquire)
        vkDestroySemaphore(s_dev, f->acquire, NULL);
    memset(f, 0, sizeof(*f));
}

static void shadowFree(void);
static void ssaoFree(void);
static void pfFree(void);

static void vkTerm(void)
{
    int i;
    if (s_dev) {
        if (s_inFrame) {            /* (the frame's commands done, nothing presented) */
            endRender();
            vkEndCommandBuffer(s_fr[s_frameNo % FRAMES].cmd);
            s_inFrame = 0;
        }
        vkDeviceWaitIdle(s_dev);
        {   /* (rebuild only, found by the validation layer 2026-11-17: "45 leaked objects" after a race) the
             * textures / buffers the game still holds when the renderer stops: their Vulkan objects go now; the
             * structs stay for a later vkReleaseTex / vkReleaseBuf, which then has nothing left to free */
            int nt = 0, nb = 0, f;
            VKTEX *t;
            VKBUF *b;
            for (t = s_liveTex; t; t = t->lnext, nt++) {
                for (f = 0; f < 6; f++)
                    if (t->face[f]) {
                        vkDestroyImageView(s_dev, t->face[f], NULL);
                        t->face[f] = VK_NULL_HANDLE;
                    }
                destroyImage(&t->im);
                destroyImage(&t->depth);
                t->lprev = NULL;
            }
            for (b = s_liveBuf; b; b = b->lnext, nb++) {
                for (f = 0; f < FRAMES; f++)
                    if (b->slot[f]) {
                        vkDestroyBuffer(s_dev, b->slot[f], NULL);
                        vkmFree(&b->mem[f]);
                        b->slot[f] = VK_NULL_HANDLE;
                    }
                b->lprev = NULL;
            }
            for (t = s_liveTex; t;) {   /* (unlinked: a later release only frees the struct) */
                VKTEX *n = t->lnext;
                t->lnext = NULL;
                t = n;
            }
            for (b = s_liveBuf; b;) {
                VKBUF *n = b->lnext;
                b->lnext = NULL;
                b = n;
            }
            s_liveTex = NULL;
            s_liveBuf = NULL;
            if (nt || nb)
                logMsg("vulkan: at the end %i textures and %i buffers were still held by the game: freed", nt, nb);
        }
        shadowFree();
        ssaoFree();
        pfFree();
        destroyImage(&s_wColor);
        destroyImage(&s_wDepth);
        s_wState = 0;
        for (i = 0; i < FRAMES; i++)
            freeFrameRes(&s_fr[i]);
        for (i = 0; i < s_nPipes; i++)
            if (s_pipes[i].p)
                vkDestroyPipeline(s_dev, s_pipes[i].p, NULL);
        free(s_pipes);
        s_pipes = NULL;
        s_lastKeyPipe = VK_NULL_HANDLE;
        s_nPipes = s_capPipes = 0;
        for (i = 0; i < 3; i++)
            if (s_aoPipe[i])
                vkDestroyPipeline(s_dev, s_aoPipe[i], NULL);
        memset(s_aoPipe, 0, sizeof(s_aoPipe));
        for (i = 0; i < 3; i++)
            if (s_pfPipe[i])
                vkDestroyPipeline(s_dev, s_pfPipe[i], NULL);
        memset(s_pfPipe, 0, sizeof(s_pfPipe));
        if (s_fxaaPipe)
            vkDestroyPipeline(s_dev, s_fxaaPipe, NULL);
        s_fxaaPipe = VK_NULL_HANDLE;
        for (i = 0; i < s_nSamplers; i++)
            vkDestroySampler(s_dev, s_samplers[i].s, NULL);
        s_nSamplers = 0;
        memset(s_stageSmp, 0, sizeof(s_stageSmp));
        if (s_smpPoint) vkDestroySampler(s_dev, s_smpPoint, NULL);
        if (s_smpLinear) vkDestroySampler(s_dev, s_smpLinear, NULL);
        if (s_smpCmp) vkDestroySampler(s_dev, s_smpCmp, NULL);
        s_smpPoint = s_smpLinear = s_smpCmp = VK_NULL_HANDLE;
        destroyImage(&s_dummy2d);
        destroyImage(&s_dummyCube);
        destroyImage(&s_dummyShadow);
        destroyImage(&s_scene);
        destroyImage(&s_final);
        destroyImage(&s_depth);
        if (s_zeroBuf) vkDestroyBuffer(s_dev, s_zeroBuf, NULL);
        if (s_fanBuf) vkDestroyBuffer(s_dev, s_fanBuf, NULL);
        if (s_rbBuf) vkDestroyBuffer(s_dev, s_rbBuf, NULL);
        vkmFree(&s_zeroMem);
        vkmFree(&s_fanMem);
        vkmFree(&s_rbMem);
        s_zeroBuf = s_fanBuf = s_rbBuf = VK_NULL_HANDLE;
        s_rbSize = 0;
        {
            VkShaderModule *sm[] = {&s_smVs2d, &s_smVs3d, &s_smPs, &s_smWater, &s_smWaterMs, &s_smFs, &s_smFxaa,
                                    &s_smAo, &s_smAoMs, &s_smPf};
            for (i = 0; i < (int)(sizeof(sm) / sizeof(sm[0])); i++)
                if (*sm[i]) {
                    vkDestroyShaderModule(s_dev, *sm[i], NULL);
                    *sm[i] = VK_NULL_HANDLE;
                }
        }
        if (s_pcache) vkDestroyPipelineCache(s_dev, s_pcache, NULL);
        if (s_chunkPool) vkDestroyDescriptorPool(s_dev, s_chunkPool, NULL);
        if (s_plMain) vkDestroyPipelineLayout(s_dev, s_plMain, NULL);
        if (s_plPost) vkDestroyPipelineLayout(s_dev, s_plPost, NULL);
        if (s_dslUbo) vkDestroyDescriptorSetLayout(s_dev, s_dslUbo, NULL);
        if (s_dslTex) vkDestroyDescriptorSetLayout(s_dev, s_dslTex, NULL);
        if (s_dslPost) vkDestroyDescriptorSetLayout(s_dev, s_dslPost, NULL);
        s_pcache = VK_NULL_HANDLE;
        s_chunkPool = VK_NULL_HANDLE;
        s_plMain = s_plPost = VK_NULL_HANDLE;
        s_dslUbo = s_dslTex = s_dslPost = VK_NULL_HANDLE;
        swapDestroy();
        if (s_cmdPool) vkDestroyCommandPool(s_dev, s_cmdPool, NULL);
        s_cmdPool = VK_NULL_HANDLE;
        vkmTerm();
        vkDestroyDevice(s_dev, NULL);
        s_dev = VK_NULL_HANDLE;
    }
    if (s_inst) {
        if (s_surface) vkDestroySurfaceKHR(s_inst, s_surface, NULL);
        if (s_dbg && vkDestroyDebugUtilsMessengerEXT) vkDestroyDebugUtilsMessengerEXT(s_inst, s_dbg, NULL);
        vkDestroyInstance(s_inst, NULL);
    }
    s_surface = VK_NULL_HANDLE;
    s_dbg = VK_NULL_HANDLE;
    s_inst = VK_NULL_HANDLE;
    s_frameNo = 0;
    s_inFrame = s_rendering = 0;
    g_d8.offTarget = NULL;
    g_d8.shPass = g_d8.aoPhase = g_d8.waterOn = 0;
    memset(g_d8.cb.shadowCtl, 0, sizeof(g_d8.cb.shadowCtl));
    s_texSet = VK_NULL_HANDLE;
    s_texCurN = 0;
    s_lastFvf = 0xffffffffu;
    s_plOn = s_plReady = 0;
    g_d8.plCount = 0;
    memset(&g_d8.plDraw, 0, sizeof(g_d8.plDraw));
}

/* ---- textures ---- */

/* (rebuild only, 2026-11-17) a texture into the live list */
static D8TEXTURE *liveTex(VKTEX *t)
{
    t->lprev = NULL;
    t->lnext = s_liveTex;
    if (s_liveTex)
        s_liveTex->lprev = t;
    s_liveTex = t;
    return &t->b;
}

static D8TEXTURE *vkCreateTex(int width, int height, int mips, const unsigned char *const *levels)
{
    VKTEX *t;
    if (!s_dev || mips < 1 || mips > 16 || width < 1 || height < 1)
        return NULL;
    t = (VKTEX *)memCalloc(1, sizeof(VKTEX));
    if (!t)
        return NULL;
    if (!createImage(&t->im, VK_FORMAT_B8G8R8A8_UNORM, width, height, mips, 1, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0) ||
        !upload(&t->im, width, height, mips, 1, levels)) {
        destroyImage(&t->im);
        memFree(t);
        return NULL;
    }
    return liveTex(t);
}

static D8TEXTURE *vkCreateCubeTex(int size, int mips, const unsigned char *const *levels)
{
    VKTEX *t;
    if (!s_dev || size < 1 || mips < 1 || mips > 16)
        return NULL;
    t = (VKTEX *)memCalloc(1, sizeof(VKTEX));
    if (!t)
        return NULL;
    t->b.cube = 1;
    if (!createImage(&t->im, VK_FORMAT_B8G8R8A8_UNORM, size, size, mips, 6, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 1) ||
        !upload(&t->im, size, size, mips, 6, levels)) {
        destroyImage(&t->im);
        memFree(t);
        return NULL;
    }
    return liveTex(t);
}

static void vkTargetEnd(void);

static void vkReleaseTex(D8TEXTURE *t)
{
    int s;
    if (!t)
        return;
    if (g_d8.offTarget == t)
        vkTargetEnd();
    for (s = 0; s < D8_STAGES; s++)
        if (g_d8.stageTex[s] == t)
            d8SetTexture((unsigned)s, NULL);
    if (s_wRefl == t)
        s_wRefl = NULL;
    for (s = 0; s < s_texCurN; s++)     /* (the cached set may name its views: made again) */
        if (s_texCur[s].v == VT(t)->im.view) {
            s_texCurN = 0;
            s_texDirty = 1;
            break;
        }
    releaseImage(&VT(t)->im, VT(t)->face, 6);
    releaseImage(&VT(t)->depth, NULL, 0);
    if (VT(t)->lprev)
        VT(t)->lprev->lnext = VT(t)->lnext;
    else if (s_liveTex == VT(t))
        s_liveTex = VT(t)->lnext;
    if (VT(t)->lnext)
        VT(t)->lnext->lprev = VT(t)->lprev;
    memFree(t);
}

/* ---- the 2D path ---- */

static void vkDraw(int primitive, const D8VERTEX *v, int count)
{
    int n = count, i, chunk;
    VkDeviceSize off;
    D8VERTEX *dst;
    VkCommandBuffer c;
    VkBuffer vb[2];
    VkDeviceSize vo[2], strides[2] = {sizeof(D8VERTEX), 0};
    if (!s_dev || g_d8.shPass || g_d8.offTarget || count < (primitive == D8PT_LINELIST ? 2 : 3))
        return;
    if (primitive == D8PT_TRIANGLEFAN)
        n = (count - 2) * 3;
    if (n > VB_VERTS)
        return;
    if (!prepare(0, primitive == D8PT_LINELIST))
        return;
    dst = (D8VERTEX *)ringAlloc((VkDeviceSize)n * sizeof(D8VERTEX), 16, &chunk, &off);
    if (!dst)
        return;
    if (primitive == D8PT_TRIANGLEFAN)
        for (i = 1; i + 1 < count; i++) {
            *dst++ = v[0];
            *dst++ = v[i];
            *dst++ = v[i + 1];
        }
    else
        memcpy(dst, v, (size_t)n * sizeof(D8VERTEX));
    c = cmd();
    vb[0] = vb[1] = frame()->chunks[chunk].buf;
    vo[0] = vo[1] = off;
    bindVertex(c, 1, vb, vo, strides);
    setTopology(c, primitive == D8PT_TRIANGLESTRIP ? VK_PRIMITIVE_TOPOLOGY_TRIANGLE_STRIP
                                 : primitive == D8PT_LINELIST ? VK_PRIMITIVE_TOPOLOGY_LINE_LIST
                                                              : VK_PRIMITIVE_TOPOLOGY_TRIANGLE_LIST);
    if (d8fCutoutSplit()) {
        stencilMode(2);
        restencil();
        vkCmdDraw(c, (unsigned)n, 1, 0, 0);
        stencilMode(3);
        restencil();
        vkCmdDraw(c, (unsigned)n, 1, 0, 0);
        stencilMode(0);
        restencil();
    } else {
        vkCmdDraw(c, (unsigned)n, 1, 0, 0);
    }
}

/* ---- the 3D path's buffers ---- */

static D8BUFFER *vkCreateBuf(int bytes, int index)
{
    VKBUF *b;
    if (!s_dev || bytes <= 0)
        return NULL;
    b = (VKBUF *)memCalloc(1, sizeof(VKBUF));
    if (!b)
        return NULL;
    b->b.shadow = (unsigned char *)memCalloc(1, (size_t)bytes);
    if (!b->b.shadow) {
        memFree(b);
        return NULL;
    }
    b->b.bytes = bytes;
    b->b.index = index;
    b->b.dirtyLo = bytes;
    b->b.dirtyHi = 0;
    b->mem[0].block = b->mem[1].block = -1;
    b->serial = 1;                  /* (the zeroed contents: version 1, no slot has it yet) */
    b->lnext = s_liveBuf;
    if (s_liveBuf)
        s_liveBuf->lprev = b;
    s_liveBuf = b;
    return &b->b;
}

static void vkReleaseBuf(D8BUFFER *bb)
{
    VKBUF *b = (VKBUF *)bb;
    int k;
    if (!b)
        return;
    for (k = 0; k < FRAMES; k++)
        if (b->slot[k])
            releaseBuffer(b->slot[k], &b->mem[k]);
    if (b->lprev)
        b->lprev->lnext = b->lnext;
    else if (s_liveBuf == b)
        s_liveBuf = b->lnext;
    if (b->lnext)
        b->lnext->lprev = b->lprev;
    memFree(b->b.shadow);
    memFree(b);
}

/* the ring copy of the whole buffer (its contents now) for this frame's draws from here on */
static int bufRename(VKBUF *b)
{
    int chunk;
    VkDeviceSize off;
    unsigned char *dst = ringAlloc((VkDeviceSize)b->b.bytes, 16, &chunk, &off);
    if (!dst)
        return 0;
    memcpy(dst, b->b.shadow, (size_t)b->b.bytes);
    s_st.copied += b->b.bytes;
    b->ringBuf = frame()->chunks[chunk].buf;
    b->ringOff = off;
    b->ringFrame = s_frameNo + 1;
    b->ringVer = b->serial;
    return 1;
}

/* this frame's slot made (once) and brought to the current contents; 0 when it cannot be (the slot was read by a
 * draw of this frame: its old contents must stay - the caller renames) */
static int slotCurrent(VKBUF *b)
{
    int f = (int)(s_frameNo % FRAMES);
    if (!b->slot[f] &&
        !createBuffer((VkDeviceSize)((b->b.bytes + 15) & ~15),
                      b->b.index ? VK_BUFFER_USAGE_INDEX_BUFFER_BIT : VK_BUFFER_USAGE_VERTEX_BUFFER_BIT,
                      VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                          VK_MEMORY_PROPERTY_DEVICE_LOCAL_BIT,
                      &b->slot[f], &b->mem[f]))
        return 0;
    if (b->ver[f] != b->serial) {
        if (b->slotRead == s_frameNo + 1)
            return 0;
        memcpy(b->mem[f].map, b->b.shadow, (size_t)b->b.bytes);
        s_st.copied += b->b.bytes;
        b->ver[f] = b->serial;
    }
    return 1;
}

/* the written range (Unlock). Into this frame's slot when no draw of this frame read the slot's bytes it changes
 * (only the range when the slot had the last contents, else all of it); otherwise the whole buffer goes to the
 * frame's ring for the following draws (Direct3D 11's UpdateSubresource renames the same way) */
static void vkUnlockBuf(D8BUFFER *bb)
{
    VKBUF *b = (VKBUF *)bb;
    int f, readNow;
    cmd();
    f = (int)(s_frameNo % FRAMES);
    readNow = b->slotRead == s_frameNo + 1;
    b->serial++;
    if (b->slot[f] && b->ver[f] == b->serial - 1 &&
        !(readNow && bb->dirtyLo < b->slotHi && bb->dirtyHi > b->slotLo)) {
        memcpy(b->mem[f].map + bb->dirtyLo, bb->shadow + bb->dirtyLo, (size_t)(bb->dirtyHi - bb->dirtyLo));
        b->ver[f] = b->serial;
        return;
    }
    if (!readNow && slotCurrent(b))
        return;
    bufRename(b);
}

/* where a draw reads the buffer now (the bytes lo .. hi of it are noted when that is this frame's slot) */
static int bufUse(VKBUF *b, int lo, int hi, VkBuffer *buf, VkDeviceSize *off)
{
    int f = (int)(s_frameNo % FRAMES);
    if (b->ringFrame == s_frameNo + 1 && b->ringVer == b->serial) {
        *buf = b->ringBuf;
        *off = b->ringOff;
        return 1;
    }
    if (!slotCurrent(b)) {
        if (!bufRename(b))
            return 0;
        *buf = b->ringBuf;
        *off = b->ringOff;
        return 1;
    }
    if (b->slotRead != s_frameNo + 1) {
        b->slotRead = s_frameNo + 1;
        b->slotLo = lo;
        b->slotHi = hi;
    } else {
        if (lo < b->slotLo)
            b->slotLo = lo;
        if (hi > b->slotHi)
            b->slotHi = hi;
    }
    *buf = b->slot[f];
    *off = 0;
    return 1;
}

/* the stream of the current FVF for a draw from buffers (vertex bytes lo .. hi read) */
static int bind3d(int lines, int lo, int hi)
{
    VkBuffer vb[2];
    VkDeviceSize vo[2], strides[2];
    VkCommandBuffer c;
    int dummy[7];
    VkVertexInputAttributeDescription at[7];
    if (!s_dev || !g_d8.stream || !fvfLayout(g_d8.curFvf, at, dummy))
        return 0;
    if (!prepare(g_d8.curFvf, lines))
        return 0;
    if (hi > g_d8.stream->bytes || lo < 0) {
        lo = 0;
        hi = g_d8.stream->bytes;
    }
    if (!bufUse((VKBUF *)g_d8.stream, lo, hi, &vb[0], &vo[0]))
        return 0;
    vb[1] = s_zeroBuf;
    vo[1] = 0;
    strides[0] = (VkDeviceSize)g_d8.streamStride;
    strides[1] = 0;
    c = cmd();
    bindVertex(c, 2, vb, vo, strides);
    return 1;
}

static void drawTwice(VkCommandBuffer c, int indexed, unsigned n, unsigned first, int base)
{
    int pass, passes = d8fCutoutSplit() ? 2 : 1;
    for (pass = 0; pass < passes; pass++) {
        if (passes == 2) {
            stencilMode(pass ? 3 : 2);
            restencil();
        }
        if (indexed)
            vkCmdDrawIndexed(c, n, 1, first, base, 0);
        else
            vkCmdDraw(c, n, 1, first, 0);
    }
    if (passes == 2) {
        stencilMode(0);
        restencil();
    }
}

static void vkDrawPrim(int primitive, int startVertex, int primCount)
{
    unsigned n;
    VkPrimitiveTopology t = topology(primitive, primCount, &n);
    VkCommandBuffer c;
    int stride = g_d8.streamStride;
    if (primCount <= 0)
        return;
    if (primitive == D8PT_TRIANGLEFAN && primCount > FAN_MAX)
        return;
    if (!bind3d(primitive == D8PT_LINELIST, startVertex * stride, (startVertex + (int)n) * stride))
        return;
    c = cmd();
    setTopology(c, t);
    if (primitive == D8PT_TRIANGLEFAN) {
        vkCmdBindIndexBuffer(c, s_fanBuf, 0, VK_INDEX_TYPE_UINT16);
        drawTwice(c, 1, (unsigned)primCount * 3, 0, startVertex);
        return;
    }
    drawTwice(c, 0, n, (unsigned)startVertex, 0);
}

static void vkDrawIndexedPrim(int primitive, int minIndex, int numVertices, int startIndex, int primCount)
{
    unsigned n;
    VkPrimitiveTopology t = topology(primitive, primCount, &n);
    VkCommandBuffer c;
    VkBuffer ib;
    VkDeviceSize io;
    (void)minIndex;
    (void)numVertices;
    if (primCount <= 0 || !g_d8.indices || primitive == D8PT_TRIANGLEFAN)
        return;
    if (!bind3d(primitive == D8PT_LINELIST, 0, g_d8.stream ? g_d8.stream->bytes : 0))
        return;
    if (!bufUse((VKBUF *)g_d8.indices, startIndex * 2, (startIndex + (int)n) * 2, &ib, &io))
        return;
    c = cmd();
    setTopology(c, t);
    vkCmdBindIndexBuffer(c, ib, io, VK_INDEX_TYPE_UINT16);
    /* (Direct3D 11's DrawIndexed: no draw of this one in a multi-pass split; AlphaCutout's split is for d8Draw and
     * DrawPrimitive only, as d8d3d11.c) */
    vkCmdDrawIndexed(c, n, 1, (unsigned)startIndex, g_d8.baseVertex, 0);
}

static void vkApplyViewport(void)
{
    s_dynDirty = 1;                 /* (set with the next draw) */
}

/* ---- clears, the scene ---- */

static void vkClear(int target, int zbuffer, unsigned color, float z)
{
    float c[4];
    if (!s_dev || g_d8.shPass || g_d8.offTarget)
        return;
    d8fColor4(color, c);
    clearIn(target, zbuffer, c, z, 0, 0, s_tgt.w, s_tgt.h);
    if (zbuffer)
        g_d8.cutMarked = 0;
}

static void vkClearRect(int target, int zbuffer, unsigned color, float z, int x0, int y0, int x1, int y1)
{
    float c[4];
    if (!s_dev || g_d8.shPass || g_d8.offTarget)
        return;
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > g_d8.width)
        x1 = g_d8.width;
    if (y1 > g_d8.height)
        y1 = g_d8.height;
    if (x0 <= 0 && y0 <= 0 && x1 >= g_d8.width && y1 >= g_d8.height) {
        vkClear(target, zbuffer, color, z);
        return;
    }
    if (x1 <= x0 || y1 <= y0 || (!target && !zbuffer))
        return;
    d8fColor4(color, c);
    clearIn(target, zbuffer, c, z, x0, y0, x1 - x0, y1 - y0);
    g_d8.dirty = 1;
}

static void vkBeginScene(void)
{
    D8VIEWPORT vp = {0, 0, 0, 0, 0.0f, 1.0f};
    if (!s_dev)
        return;
    cmd();
    setTarget(&s_frameTgt);
    vp.width = (unsigned)g_d8.width;
    vp.height = (unsigned)g_d8.height;
    d8SetViewport(&vp);
    g_d8.dirty = 1;
    g_d8.xfDirty = 1;
    s_uboDirty = 0x3f;
}

/* ---- the modern shadow map ---- */

static void shadowFree(void)
{
    int i, k;
    for (i = 0; i < SH_LAYERS; i++) {
        if (s_shLayer[i])
            vkDestroyImageView(s_dev, s_shLayer[i], NULL);
        s_shLayer[i] = VK_NULL_HANDLE;
        for (k = 0; k < 2; k++) {
            if (s_shsLayer[k][i])
                vkDestroyImageView(s_dev, s_shsLayer[k][i], NULL);
            s_shsLayer[k][i] = VK_NULL_HANDLE;
        }
    }
    destroyImage(&s_sh);
    destroyImage(&s_shs[0]);
    destroyImage(&s_shs[1]);
    s_shSize = s_shLayers = s_shsSize[0] = s_shsSize[1] = 0;
}

static int shadowCreate(int size, int layers)
{
    VkImageUsageFlags u = VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT | VK_IMAGE_USAGE_SAMPLED_BIT |
                          VK_IMAGE_USAGE_TRANSFER_SRC_BIT;
    int i, k;
    if (s_sh.img && s_shSize == size && s_shLayers == layers)
        return 1;
    if (s_sh.img) {                 /* (the old maps may be in use by the frames in flight) */
        endRender();
        if (s_inFrame)
            flushWait();
        vkDeviceWaitIdle(s_dev);
    }
    shadowFree();
    if (!createImage(&s_sh, VK_FORMAT_D32_SFLOAT, size, size, 1, layers, 1, u, 0)) {
        logErr("vulkan: no %i x %i x %i shadow map", size, size, layers);
        return 0;
    }
    for (i = 0; i < layers; i++)
        if (!(s_shLayer[i] = makeView(s_sh.img, VK_FORMAT_D32_SFLOAT, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_DEPTH_BIT,
                                      0, 1, i, 1))) {
            shadowFree();
            return 0;
        }
    s_shSize = size;
    s_shLayers = layers;
    for (k = 0; k < 2; k++) {       /* the extra maps: half the side, at least 256 (as d8d3d11.c) */
        static const char *const what[2] = {"level", "characters'"};
        int s = size / 2 < 256 ? 256 : size / 2;
        if (!createImage(&s_shs[k], VK_FORMAT_D32_SFLOAT, s, s, 1, layers, 1, u, 0)) {
            logErr("vulkan: no %i x %i %s shadow map", s, s, what[k]);
            continue;
        }
        for (i = 0; i < layers; i++)
            s_shsLayer[k][i] = makeView(s_shs[k].img, VK_FORMAT_D32_SFLOAT, VK_IMAGE_VIEW_TYPE_2D,
                                        VK_IMAGE_ASPECT_DEPTH_BIT, 0, 1, i, 1);
        s_shsSize[k] = s;
        logMsg("vulkan: the %s shadow map %i x %i, %i layer(s) (D32)", what[k], s, s, layers);
    }
    logMsg("vulkan: shadow map %i x %i, %i layer(s) (D32)", size, size, layers);
    return 1;
}

static int vkShadowBegin(int size, int layers, const float *basis)
{
    if (layers < 1)
        layers = 1;
    if (layers > SH_LAYERS)
        layers = SH_LAYERS;
    if (!s_dev || g_d8.shPass || !shadowCreate(size, layers))
        return 0;
    cmd();
    s_shSavedTgt = s_tgt;
    memcpy(s_shSavedView, g_d8.xf.view, sizeof(s_shSavedView));
    memcpy(s_shSavedProj, g_d8.xf.proj, sizeof(s_shSavedProj));
    memcpy(g_d8.xf.shadowVP, basis, sizeof(g_d8.xf.shadowVP));
    g_d8.xfDirty = 1;
    g_d8.shPass = 1;
    s_shCur = -1;
    s_texDirty = 1;
    return 1;
}

/* the casters' target: layer `layer` of map k (-1 the dynamic one) */
static void shadowTarget(int k, int layer)
{
    TARGET t;
    memset(&t, 0, sizeof(t));
    t.depth = k >= 0 ? &s_shs[k] : &s_sh;
    t.depthView = k >= 0 ? s_shsLayer[k][layer] : s_shLayer[layer];
    t.w = t.h = k >= 0 ? s_shsSize[k] : s_shSize;
    t.kind = TG_SHADOW;
    setTarget(&t);
}

static void vkShadowLayer(int layer, const float *lightView, const float *lightProj)
{
    float none[4] = {0, 0, 0, 0};
    int k;
    if (!s_dev || !g_d8.shPass || layer < 0 || layer >= s_shLayers)
        return;
    s_shCur = layer;
    for (k = 0; k < 2; k++)         /* the extra maps' layer cleared too */
        if (s_shsSize[k] && s_shsLayer[k][layer]) {
            shadowTarget(k, layer);
            clearIn(0, 1, none, 1.0f, 0, 0, s_tgt.w, s_tgt.h);
        }
    shadowTarget(-1, layer);
    clearIn(0, 1, none, 1.0f, 0, 0, s_tgt.w, s_tgt.h);
    memcpy(g_d8.xf.view, lightView, sizeof(g_d8.xf.view));
    memcpy(g_d8.xf.proj, lightProj, sizeof(g_d8.xf.proj));
    g_d8.xfDirty = 1;
}

static void vkShadowEnd(void)
{
    if (!s_dev || !g_d8.shPass)
        return;
    g_d8.shPass = 0;
    s_shCur = -1;
    setTarget(&s_shSavedTgt);       /* (as Direct3D 11: the views that were bound before the pass) */
    memcpy(g_d8.xf.view, s_shSavedView, sizeof(g_d8.xf.view));
    memcpy(g_d8.xf.proj, s_shSavedProj, sizeof(g_d8.xf.proj));
    g_d8.xfDirty = 1;
    g_d8.dirty = 1;
    s_uboDirty |= 1u << UB_SHADOW;
}

static int vkShadowExtraSize(int k)
{
    return k >= 0 && k < 2 ? s_shsSize[k] : 0;
}

static void vkShadowExtraLayer(int k)
{
    if (!s_dev || !g_d8.shPass || s_shCur < 0 || k > 1 || (k >= 0 && !s_shsSize[k]))
        return;
    shadowTarget(k, s_shCur);
}

static int readback(VKIMG *im, int layer, VkImageAspectFlags aspect, int bpp, unsigned char **out);

static int vkShadowStats(int layer, int *covered, float *minDepth)
{
    unsigned char *data;
    int n = 0, i;
    float lo = 1.0f;
    if (!s_sh.img || g_d8.shPass || layer < 0 || layer >= s_shLayers)
        return 0;
    if (!readback(&s_sh, layer, VK_IMAGE_ASPECT_DEPTH_BIT, 4, &data))
        return 0;
    for (i = 0; i < s_sh.w * s_sh.h; i++) {
        float d = ((const float *)data)[i];
        if (d < 1.0f) {
            n++;
            if (d < lo)
                lo = d;
        }
    }
    *covered = n;
    *minDepth = lo;
    return 1;
}

static int vkShadowReady(void)
{
    return s_sh.img != VK_NULL_HANDLE;
}

static void vkShadowParams(void)
{
    s_uboDirty |= 1u << UB_SHADOW;
}

/* ---- the reflections' render targets ---- */

static D8TEXTURE *vkCreateRenderCube(int size)
{
    VKTEX *t;
    int f, mips = 1;
    if (!s_dev || size < 8)
        return NULL;
    while ((size >> mips) > 0)
        mips++;
    t = (VKTEX *)memCalloc(1, sizeof(VKTEX));
    if (!t)
        return NULL;
    t->b.cube = 1;
    t->b.width = t->b.height = size;
    t->rt = 1;
    if (!createImage(&t->im, VK_FORMAT_B8G8R8A8_UNORM, size, size, mips, 6, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT |
                         VK_IMAGE_USAGE_TRANSFER_DST_BIT, 1) ||
        !createImage(&t->depth, s_depthFmt, size, size, 1, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0)) {
        destroyImage(&t->im);
        destroyImage(&t->depth);
        memFree(t);
        return NULL;
    }
    for (f = 0; f < 6; f++)
        t->face[f] = makeView(t->im.img, VK_FORMAT_B8G8R8A8_UNORM, VK_IMAGE_VIEW_TYPE_2D, VK_IMAGE_ASPECT_COLOR_BIT, 0, 1,
                              f, 1);
    return liveTex(t);
}

static D8TEXTURE *vkCreateRenderTex(int width, int height)
{
    VKTEX *t;
    if (!s_dev || width < 8 || height < 8)
        return NULL;
    t = (VKTEX *)memCalloc(1, sizeof(VKTEX));
    if (!t)
        return NULL;
    t->b.width = width;
    t->b.height = height;
    t->rt = 1;
    if (!createImage(&t->im, VK_FORMAT_B8G8R8A8_UNORM, width, height, 1, 1, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT | VK_IMAGE_USAGE_TRANSFER_SRC_BIT,
                     0) ||
        !createImage(&t->depth, s_depthFmt, width, height, 1, 1, 1, VK_IMAGE_USAGE_DEPTH_STENCIL_ATTACHMENT_BIT, 0)) {
        destroyImage(&t->im);
        destroyImage(&t->depth);
        memFree(t);
        return NULL;
    }
    return liveTex(t);
}

static int vkTargetBegin(D8TEXTURE *tt, int face, unsigned color)
{
    VKTEX *t = VT(tt);
    TARGET tg;
    float c[4];
    int s;
    if (!s_dev || g_d8.shPass || !t || face < 0 || face > 5 || !t->rt || (!t->b.cube && face) ||
        !(t->b.cube ? t->face[face] : t->im.aview) || !t->depth.img)
        return 0;
    cmd();
    if (!g_d8.offTarget)
        s_mainCutMarked = g_d8.cutMarked;
    for (s = 0; s < D8_STAGES; s++)     /* not read while it is drawn into */
        if (g_d8.stageTex[s] == tt)
            g_d8.stageTex[s] = NULL;
    g_d8.offTarget = tt;
    memset(&tg, 0, sizeof(tg));
    tg.color = &t->im;
    tg.colorView = t->b.cube ? t->face[face] : t->im.aview;
    tg.depth = &t->depth;
    tg.depthView = t->depth.aview;
    tg.w = t->b.width;
    tg.h = t->b.height;
    tg.kind = TG_RT;
    setTarget(&tg);
    d8fColor4(color, c);
    clearIn(1, 1, c, 1.0f, 0, 0, tg.w, tg.h);
    g_d8.cutMarked = 0;
    g_d8.dirty = 1;
    return 1;
}

static void vkTargetEnd(void)
{
    if (!g_d8.offTarget || !s_dev)
        return;
    g_d8.offTarget = NULL;
    setTarget(&s_frameTgt);
    g_d8.cutMarked = s_mainCutMarked;
    g_d8.dirty = 1;
}

/* a cube target's smaller levels from its faces (blits, as Direct3D 11's GenerateMips: a box filter) */
static void vkGenerateMips(D8TEXTURE *tt)
{
    VKTEX *t = VT(tt);
    VkCommandBuffer c;
    VkImageMemoryBarrier b;
    int m;
    if (!s_dev || !t || !t->b.cube || !t->rt || t->im.mips < 2)
        return;
    c = cmd();
    layout(&t->im, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    memset(&b, 0, sizeof(b));
    b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
    b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
    b.image = t->im.img;
    b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
    b.subresourceRange.levelCount = 1;
    b.subresourceRange.layerCount = 6;
    b.srcAccessMask = VK_ACCESS_MEMORY_WRITE_BIT;
    b.dstAccessMask = VK_ACCESS_MEMORY_READ_BIT;
    for (m = 1; m < t->im.mips; m++) {
        VkImageBlit r;
        int sw = t->im.w >> (m - 1), dw = t->im.w >> m;
        b.subresourceRange.baseMipLevel = (unsigned)(m - 1);
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                             &b);
        memset(&r, 0, sizeof(r));
        r.srcSubresource.aspectMask = r.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r.srcSubresource.mipLevel = (unsigned)(m - 1);
        r.dstSubresource.mipLevel = (unsigned)m;
        r.srcSubresource.layerCount = r.dstSubresource.layerCount = 6;
        r.srcOffsets[1].x = r.srcOffsets[1].y = sw < 1 ? 1 : sw;
        r.dstOffsets[1].x = r.dstOffsets[1].y = dw < 1 ? 1 : dw;
        r.srcOffsets[1].z = r.dstOffsets[1].z = 1;
        vkCmdBlitImage(c, t->im.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, t->im.img,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r, VK_FILTER_LINEAR);
    }
    /* the levels 0 .. mips - 2 are TRANSFER_SRC, the last TRANSFER_DST: all to TRANSFER_SRC, tracked as one */
    b.subresourceRange.baseMipLevel = (unsigned)(t->im.mips - 1);
    b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
    b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1, &b);
    t->im.layout = VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL;
    layout(&t->im, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

/* ---- copies of the frame (the water pass, SSAO) ---- */

/* the frame's colour (resolved) into dst, its depth into ddst (same samples) */
static void copyFrame(VKIMG *dst, VKIMG *ddst)
{
    VkCommandBuffer c = cmd();
    VKIMG *src = s_frameTgt.color;
    endRender();
    layout(src, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    layout(dst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
    if (src->samples > 1) {
        VkImageResolve r;
        memset(&r, 0, sizeof(r));
        r.srcSubresource.aspectMask = r.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r.srcSubresource.layerCount = r.dstSubresource.layerCount = 1;
        r.extent.width = (unsigned)src->w;
        r.extent.height = (unsigned)src->h;
        r.extent.depth = 1;
        vkCmdResolveImage(c, src->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst->img,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    } else {
        VkImageCopy r;
        memset(&r, 0, sizeof(r));
        r.srcSubresource.aspectMask = r.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r.srcSubresource.layerCount = r.dstSubresource.layerCount = 1;
        r.extent.width = (unsigned)src->w;
        r.extent.height = (unsigned)src->h;
        r.extent.depth = 1;
        vkCmdCopyImage(c, src->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, dst->img, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL,
                       1, &r);
    }
    if (ddst) {
        VkImageCopy r;
        layout(&s_depth, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        layout(ddst, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        memset(&r, 0, sizeof(r));
        r.srcSubresource.aspectMask = r.dstSubresource.aspectMask = VK_IMAGE_ASPECT_DEPTH_BIT;
        r.srcSubresource.layerCount = r.dstSubresource.layerCount = 1;
        r.extent.width = (unsigned)s_depth.w;
        r.extent.height = (unsigned)s_depth.h;
        r.extent.depth = 1;
        vkCmdCopyImage(c, s_depth.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, ddst->img,
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    }
    layout(dst, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    if (ddst)
        layout(ddst, VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
}

static int copiesMake(VKIMG *col, VKIMG *dep)
{
    return createImage(col, VK_FORMAT_B8G8R8A8_UNORM, g_d8.width, g_d8.height, 1, 1, 1,
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0) &&
           createImage(dep, s_depthFmt, g_d8.width, g_d8.height, 1, 1, g_d8.samples,
                       VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0);
}

static int waterInit(void)
{
    if (s_wState)
        return s_wState > 0;
    s_wState = -1;
    if (!s_depthSampled) {
        logErr("vulkan: the depth format cannot be sampled: no water pass");
        return 0;
    }
    if (!copiesMake(&s_wColor, &s_wDepth))
        return 0;
    s_wW = g_d8.width;
    s_wH = g_d8.height;
    s_wState = 1;
    logMsg("vulkan: water pass ready (%ix%i copies, depth %s)", g_d8.width, g_d8.height,
           g_d8.samples > 1 ? "multisampled" : "single-sampled");
    return 1;
}

static int vkWaterCapture(void)
{
    if (!s_dev || g_d8.offTarget || g_d8.shPass || !waterInit())
        return 0;
    copyFrame(&s_wColor, &s_wDepth);
    s_texDirty = 1;
    return 1;
}

static int vkWaterBegin(const D8WATER *p, D8TEXTURE *refl)
{
    if (!s_dev || s_wState <= 0 || g_d8.offTarget || g_d8.shPass)
        return 0;
    s_water = *p;
    s_uboDirty |= 1u << UB_WATER;
    s_wRefl = refl;
    g_d8.waterOn = 1;
    g_d8.dirty = 1;
    return 1;
}

static void vkWaterEnd(void)
{
    if (!s_dev || !g_d8.waterOn)
        return;
    g_d8.waterOn = 0;
    s_wRefl = NULL;
    g_d8.dirty = 1;
}

/* ---- full-screen passes (FXAA, SSAO) ---- */

/* a post pass: frag pipeline p into target img (view, w x h; viewport vx, vy, vw, vh), the constants (bytes) and
 * up to 3 images with their samplers */
static void postPass(VkPipeline p, VKIMG *img, VkImageView view, float vx, float vy, float vw, float vh,
                     const void *cb, VkDeviceSize cbBytes, VkImageView *views, VkSampler *smps, int n)
{
    TARGET t;
    VkDescriptorSet set;
    VkDescriptorBufferInfo bi;
    VkDescriptorImageInfo ii[3];
    VkWriteDescriptorSet w[2];
    VkViewport v;
    VkRect2D sc;
    VkCommandBuffer c;
    unsigned char *dst;
    VkDeviceSize off;
    uint32_t doff;
    int chunk, i;
    if (!p)
        return;
    dst = ringAlloc(cbBytes, s_props.limits.minUniformBufferOffsetAlignment, &chunk, &off);
    set = allocSet(s_dslPost);
    if (!dst || !set)
        return;
    memcpy(dst, cb, (size_t)cbBytes);
    bi.buffer = frame()->chunks[chunk].buf;
    bi.offset = 0;
    bi.range = cbBytes;
    for (i = 0; i < 3; i++) {
        ii[i].imageView = i < n ? views[i] : views[0];
        ii[i].sampler = i < n ? smps[i] : smps[0];
        ii[i].imageLayout = VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL;
    }
    memset(w, 0, sizeof(w));
    w[0].sType = w[1].sType = VK_STRUCTURE_TYPE_WRITE_DESCRIPTOR_SET;
    w[0].dstSet = w[1].dstSet = set;
    w[0].dstBinding = 0;
    w[0].descriptorCount = 1;
    w[0].descriptorType = VK_DESCRIPTOR_TYPE_UNIFORM_BUFFER_DYNAMIC;
    w[0].pBufferInfo = &bi;
    w[1].dstBinding = 1;
    w[1].descriptorCount = 3;
    w[1].descriptorType = VK_DESCRIPTOR_TYPE_COMBINED_IMAGE_SAMPLER;
    w[1].pImageInfo = ii;
    vkUpdateDescriptorSets(s_dev, 2, w, 0, NULL);
    memset(&t, 0, sizeof(t));
    t.color = img;
    t.colorView = view;
    t.w = img->w;
    t.h = img->h;
    t.kind = TG_FRAME;
    setTarget(&t);
    beginRender();
    c = cmd();
    vkCmdBindPipeline(c, VK_PIPELINE_BIND_POINT_GRAPHICS, p);
    doff = (uint32_t)off;
    vkCmdBindDescriptorSets(c, VK_PIPELINE_BIND_POINT_GRAPHICS, s_plPost, 0, 1, &set, 1, &doff);
    v.x = vx;
    v.y = vy;
    v.width = vw;
    v.height = vh;
    v.minDepth = 0.0f;
    v.maxDepth = 1.0f;
    sc.offset.x = sc.offset.y = 0;
    sc.extent.width = (unsigned)img->w;
    sc.extent.height = (unsigned)img->h;
    vkCmdSetViewport(c, 0, 1, &v);
    vkCmdSetScissor(c, 0, 1, &sc);
    vkCmdDraw(c, 3, 1, 0, 0);
    endRender();
    s_curPipe = VK_NULL_HANDLE;
    s_boundTex = s_boundUbo = VK_NULL_HANDLE;
    s_dynDirty = 1;
    s_dynValid = 0;                 /* (a pipeline without the main pipelines' dynamic states was bound) */
    s_vbCount = 0;
    s_topoCur = -1;
}

/* ---- SSAO (as d8d3d11.c: the weights in the frame's alpha, the depth; half resolution; blur; the frame x 1 - ao) ---- */

typedef struct CBAO {
    float vp[4], proj[4], par[4], half[4];
} CBAO;

static void ssaoFree(void)
{
    destroyImage(&s_aoColor);
    destroyImage(&s_aoDepth);
    destroyImage(&s_aoT[0]);
    destroyImage(&s_aoT[1]);
    s_aoState = 0;
    g_d8.aoPhase = 0;
}

static int ssaoInit(void)
{
    VkShaderModule ps = g_d8.samples > 1 ? s_smAoMs : s_smAo;
    int k;
    if (s_aoState)
        return s_aoState > 0;
    s_aoState = -1;
    if (!s_depthSampled)
        return 0;
    if (!copiesMake(&s_aoColor, &s_aoDepth))
        return 0;
    s_aoHalfW = (g_d8.width + 1) / 2;
    s_aoHalfH = (g_d8.height + 1) / 2;
    for (k = 0; k < 2; k++)
        if (!createImage(&s_aoT[k], VK_FORMAT_R16G16_SFLOAT, s_aoHalfW, s_aoHalfH, 1, 1, 1,
                         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0))
            return 0;
    for (k = 0; k < 2; k++)
        if (!s_aoPipe[k] && !(s_aoPipe[k] = postPipeline(ps, k, VK_FORMAT_R16G16_SFLOAT, 1, 0)))
            return 0;
    /* (test aid RCCARSRE_AODEBUG=1: pscomp's 1 - ao written as grey, no blend) */
    if (envOn("RCCARSRE_AODEBUG"))
        logMsg("vulkan: RCCARSRE_AODEBUG: the SSAO term is shown (white: none, black: full)");
    if (!s_aoPipe[2] &&
        !(s_aoPipe[2] = postPipeline(ps, 2, VK_FORMAT_B8G8R8A8_UNORM, g_d8.samples, envOn("RCCARSRE_AODEBUG") ? 0 : 1)))
        return 0;
    s_aoState = 1;
    logMsg("vulkan: SSAO ready (%ix%i, half %ix%i, depth %s)", g_d8.width, g_d8.height, s_aoHalfW, s_aoHalfH,
           g_d8.samples > 1 ? "multisampled, sample 0" : "single-sampled");
    return 1;
}

static void vkSsaoBegin(void)
{
    int on = g_modern.ssao && s_dev && !g_d8.offTarget && !g_d8.shPass && g_d8.xf.proj[11] != 0.0f && g_d8.vrPhase != 2;
    if (g_d8.aoPhase != on) {
        g_d8.aoPhase = on;
        g_d8.dirty = 1;
    }
}

static void vkSsaoApply(float radius, float strength)
{
    CBAO c;
    VkImageView v[3];
    VkSampler s[3];
    int k;
    if (!g_d8.aoPhase)
        return;
    g_d8.aoPhase = 0;
    g_d8.dirty = 1;
    if (!s_dev || g_d8.offTarget || g_d8.shPass || g_d8.xf.proj[11] == 0.0f || !g_d8.vp.width || !g_d8.vp.height ||
        strength <= 0.0f || !ssaoInit())
        return;
    copyFrame(&s_aoColor, &s_aoDepth);
    memset(&c, 0, sizeof(c));
    c.vp[0] = (float)g_d8.vp.x, c.vp[1] = (float)g_d8.vp.y, c.vp[2] = (float)g_d8.vp.width,
    c.vp[3] = (float)g_d8.vp.height;
    c.proj[0] = g_d8.xf.proj[0], c.proj[1] = g_d8.xf.proj[5], c.proj[2] = g_d8.xf.proj[10],
    c.proj[3] = g_d8.xf.proj[14];
    c.par[0] = radius, c.par[1] = strength;
    c.half[0] = (float)s_aoHalfW, c.half[1] = (float)s_aoHalfH;
    c.half[2] = 1.0f / (float)s_aoHalfW, c.half[3] = 1.0f / (float)s_aoHalfH;
    s[0] = s[1] = s[2] = s_smpPoint;
    /* the half resolution passes over the viewport's half */
    layout(&s_aoT[1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    v[0] = s_aoDepth.view, v[1] = s_aoColor.view, v[2] = s_aoT[1].view;
    postPass(s_aoPipe[0], &s_aoT[0], s_aoT[0].aview, (float)(g_d8.vp.x / 2), (float)(g_d8.vp.y / 2),
             (float)((g_d8.vp.width + 1) / 2), (float)((g_d8.vp.height + 1) / 2), &c, sizeof(c), v, s, 3);
    for (k = 0; k < 2; k++) {       /* the blur: across, then down */
        VKIMG *in = &s_aoT[k == 0 ? 0 : 1], *out = &s_aoT[k == 0 ? 1 : 0];
        c.par[2] = k == 0 ? 1.0f : 0.0f, c.par[3] = k == 0 ? 0.0f : 1.0f;
        v[2] = readable(in);
        postPass(s_aoPipe[1], out, out->aview, (float)(g_d8.vp.x / 2), (float)(g_d8.vp.y / 2),
                 (float)((g_d8.vp.width + 1) / 2), (float)((g_d8.vp.height + 1) / 2), &c, sizeof(c), v, s, 3);
    }
    /* the frame x (1 - ao) */
    v[2] = readable(&s_aoT[0]);
    postPass(s_aoPipe[2], s_frameTgt.color, s_frameTgt.colorView, (float)g_d8.vp.x, (float)g_d8.vp.y,
             (float)g_d8.vp.width, (float)g_d8.vp.height, &c, sizeof(c), v, s, 3);
    setTarget(&s_frameTgt);
    g_d8.xfDirty = 1;
    s_texDirty = 1;
}

/* ---- tone mapping and bloom ([Graphics] ToneMap / Bloom; as d8d3d11.c d11PostFx, shaders\postfx.frag) ---- */

typedef struct CBPF {
    float vp[4], size[4], par[4], par2[4];
} CBPF;

static void pfFree(void)
{
    destroyImage(&s_pfColor);
    destroyImage(&s_pfT[0]);
    destroyImage(&s_pfT[1]);
    s_pfState = 0;
}

static int pfInit(void)
{
    int k;
    if (s_pfState > 0 && (s_pfColor.w != g_d8.width || s_pfColor.h != g_d8.height))
        pfFree();                   /* (another target size) */
    if (s_pfState)
        return s_pfState > 0;
    s_pfState = -1;
    if (!s_smPf)
        return 0;
    s_pfQW = (g_d8.width + 3) / 4;
    s_pfQH = (g_d8.height + 3) / 4;
    if (!createImage(&s_pfColor, VK_FORMAT_B8G8R8A8_UNORM, g_d8.width, g_d8.height, 1, 1, 1,
                     VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_TRANSFER_DST_BIT, 0))
        return 0;
    for (k = 0; k < 2; k++)
        if (!createImage(&s_pfT[k], VK_FORMAT_R16G16B16A16_SFLOAT, s_pfQW, s_pfQH, 1, 1, 1,
                         VK_IMAGE_USAGE_SAMPLED_BIT | VK_IMAGE_USAGE_COLOR_ATTACHMENT_BIT, 0))
            return 0;
    for (k = 0; k < 2; k++)
        if (!s_pfPipe[k] && !(s_pfPipe[k] = postPipeline(s_smPf, k, VK_FORMAT_R16G16B16A16_SFLOAT, 1, 0)))
            return 0;
    if (!s_pfPipe[2] && !(s_pfPipe[2] = postPipeline(s_smPf, 2, VK_FORMAT_B8G8R8A8_UNORM, g_d8.samples, 0)))
        return 0;
    s_pfState = 1;
    logMsg("vulkan: tone mapping / bloom ready (%ix%i, bloom %ix%i)", g_d8.width, g_d8.height, s_pfQW, s_pfQH);
    return 1;
}

static void vkPostFx(void)
{
    CBPF c;
    VkImageView v[3];
    VkSampler s[3];
    float qx, qy, qw, qh;
    int k;
    if (!s_dev || g_d8.offTarget || g_d8.shPass || g_d8.vrPhase || !g_d8.vp.width || !g_d8.vp.height || !pfInit())
        return;
    copyFrame(&s_pfColor, NULL);
    memset(&c, 0, sizeof(c));
    c.vp[0] = (float)g_d8.vp.x, c.vp[1] = (float)g_d8.vp.y, c.vp[2] = (float)g_d8.vp.width,
    c.vp[3] = (float)g_d8.vp.height;
    c.size[0] = 1.0f / (float)g_d8.width, c.size[1] = 1.0f / (float)g_d8.height;
    c.size[2] = 1.0f / (float)s_pfQW, c.size[3] = 1.0f / (float)s_pfQH;
    c.par[0] = g_modern.exposure, c.par[1] = g_modern.bloom ? g_modern.bloomStrength : 0.0f;
    c.par[2] = g_modern.bloomThreshold, c.par[3] = (float)g_modern.toneMap;
    c.par2[0] = g_modern.saturation, c.par2[1] = g_modern.contrast;
    s[0] = s[1] = s[2] = s_smpLinear;
    layout(&s_pfT[0], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    layout(&s_pfT[1], VK_IMAGE_LAYOUT_SHADER_READ_ONLY_OPTIMAL);
    v[0] = s_pfColor.view, v[1] = s_pfT[1].view, v[2] = s_pfColor.view;
    if (c.par[1] > 0.0f) {
        /* the quarter-resolution passes over the viewport's quarter */
        qx = (float)(g_d8.vp.x / 4);
        qy = (float)(g_d8.vp.y / 4);
        qw = (float)((g_d8.vp.x + g_d8.vp.width + 3) / 4 - g_d8.vp.x / 4);
        qh = (float)((g_d8.vp.y + g_d8.vp.height + 3) / 4 - g_d8.vp.y / 4);
        postPass(s_pfPipe[0], &s_pfT[0], s_pfT[0].aview, qx, qy, qw, qh, &c, sizeof(c), v, s, 3);
        for (k = 0; k < 4; k++) {   /* the blur: across, down; then again with a wider step */
            VKIMG *in = &s_pfT[(k & 1) ? 1 : 0], *out = &s_pfT[(k & 1) ? 0 : 1];
            float step = k < 2 ? 1.0f : 2.5f;
            c.par2[2] = (k & 1) ? 0.0f : step, c.par2[3] = (k & 1) ? step : 0.0f;
            v[1] = readable(in);
            postPass(s_pfPipe[1], out, out->aview, qx, qy, qw, qh, &c, sizeof(c), v, s, 3);
        }
    }
    v[1] = readable(&s_pfT[0]);
    postPass(s_pfPipe[2], s_frameTgt.color, s_frameTgt.colorView, (float)g_d8.vp.x, (float)g_d8.vp.y,
             (float)g_d8.vp.width, (float)g_d8.vp.height, &c, sizeof(c), v, s, 3);
    setTarget(&s_frameTgt);
    g_d8.xfDirty = 1;
    s_texDirty = 1;
}

static void vkGpuTimer(int slot, int end)
{
    static int said;
    (void)slot, (void)end;
    if (!said && envOn("RCCARSRE_GPUTIME")) {
        said = 1;
        logMsg("vulkan: RCCARSRE_GPUTIME is not measured on Vulkan (interim)");
    }
}

/* ---- the point lights ---- */

static void vkPointLightsSet(const CBPLIGHTS *d)
{
    if (!s_plReady)
        return;
    s_pl = *d;
    s_uboDirty |= 1u << UB_PLIGHTS;
}

static void vkPointLightDraw(void)
{
    if (s_plReady)
        s_uboDirty |= 1u << UB_PLDRAW;
}

static int vkPointLightShader(int on)
{
    if (!s_plReady)
        return 0;
    s_plOn = on != 0;
    return s_plOn;
}

static void vkShaderRefresh(void)
{
    /* (the pipeline is chosen per draw: Shadows' variant follows g_modern.shadows by itself) */
}

/* ---- read-backs, Present ---- */

/* layer `layer` of im (aspect, bpp bytes a texel) into the read-back buffer, waited for; *out: its rows (w x bpp) */
static int readback(VKIMG *im, int layer, VkImageAspectFlags aspect, int bpp, unsigned char **out)
{
    VkDeviceSize size = (VkDeviceSize)im->w * (VkDeviceSize)im->h * (VkDeviceSize)bpp;
    VkBufferImageCopy r;
    VkImageLayout old;
    if (size > s_rbSize) {
        if (s_rbBuf) {
            vkDeviceWaitIdle(s_dev);
            vkDestroyBuffer(s_dev, s_rbBuf, NULL);
            vkmFree(&s_rbMem);
        }
        s_rbSize = 0;
        if (!createBuffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT |
                              VK_MEMORY_PROPERTY_HOST_CACHED_BIT, &s_rbBuf, &s_rbMem) &&
            !createBuffer(size, VK_BUFFER_USAGE_TRANSFER_DST_BIT,
                          VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT, &s_rbBuf, &s_rbMem))
            return 0;
        s_rbSize = size;
    }
    old = im->layout;
    layout(im, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
    memset(&r, 0, sizeof(r));
    r.imageSubresource.aspectMask = aspect;
    r.imageSubresource.baseArrayLayer = (unsigned)layer;
    r.imageSubresource.layerCount = 1;
    r.imageExtent.width = (unsigned)im->w;
    r.imageExtent.height = (unsigned)im->h;
    r.imageExtent.depth = 1;
    vkCmdCopyImageToBuffer(cmd(), im->img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s_rbBuf, 1, &r);
    if (old != VK_IMAGE_LAYOUT_UNDEFINED)
        layout(im, old);
    flushWait();
    *out = s_rbMem.map;
    return 1;
}

/* debug aid: the frame's picture (the final image, as Direct3D 11's back buffer) as a 24-bit BMP */
static int vkSaveBackBuffer(const char *path)
{
    unsigned char *px;
    if (!s_dev || !readback(&s_final, 0, VK_IMAGE_ASPECT_COLOR_BIT, 4, &px))
        return 0;
    return d8fWriteBmp(path, px, s_final.w, s_final.h, s_final.w * 4);
}

static unsigned char *vkCopyBackBuffer(int *w, int *h)
{
    unsigned char *px, *out;
    int i;
    if (!s_dev || !readback(&s_final, 0, VK_IMAGE_ASPECT_COLOR_BIT, 4, &px))
        return NULL;
    out = (unsigned char *)malloc((size_t)s_final.w * (size_t)s_final.h * 4);
    if (!out)
        return NULL;
    memcpy(out, px, (size_t)s_final.w * (size_t)s_final.h * 4);
    for (i = 0; i < s_final.w * s_final.h; i++)
        out[i * 4 + 3] = 255;
    *w = s_final.w;
    *h = s_final.h;
    return out;
}

/* before Present: the scene into the final image (resolved, or through FXAA) */
static void finishFrame(void)
{
    VkCommandBuffer c = cmd();
    endRender();
    if (!s_scene.img)
        return;
    if (!s_fxaa) {
        VkImageResolve r;
        layout(&s_scene, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        layout(&s_final, VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL);
        memset(&r, 0, sizeof(r));
        r.srcSubresource.aspectMask = r.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        r.srcSubresource.layerCount = r.dstSubresource.layerCount = 1;
        r.extent.width = (unsigned)s_scene.w;
        r.extent.height = (unsigned)s_scene.h;
        r.extent.depth = 1;
        vkCmdResolveImage(c, s_scene.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s_final.img,
                          VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &r);
    } else {
        float rcp[4];
        VkImageView v = readable(&s_scene);
        VkSampler s = s_smpLinear;
        if (!s_fxaaPipe)
            s_fxaaPipe = postPipeline(s_smFxaa, 0, VK_FORMAT_B8G8R8A8_UNORM, 1, 0);
        rcp[0] = 1.0f / (float)g_d8.width;
        rcp[1] = 1.0f / (float)g_d8.height;
        rcp[2] = rcp[3] = 0.0f;
        postPass(s_fxaaPipe, &s_final, s_final.aview, 0.0f, 0.0f, (float)g_d8.width, (float)g_d8.height, rcp,
                 sizeof(rcp), &v, &s, 1);
    }
}

static void vkPresent(void)
{
    FRAME *f;
    VkCommandBuffer c;
    VkSubmitInfo si;
    VkPresentInfoKHR pi;
    VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
    unsigned img = 0;
    int acquired = 0, w, h;
    VkResult r;
    double tp0 = s_st.on > 0 ? nowMs() : 0.0, ta;
    if (!s_dev)
        return;
    c = cmd();
    f = frame();
    g_d8.presentN++;
    vkTargetEnd();                  /* (never left open) */
    finishFrame();
    d8fFrameDump(vkSaveBackBuffer);
    devPresent();                   /* (modern: a screenshot asked for) */
    c = cmd();
    /* the swapchain: made again when the window's size or the VSync changed */
    vkpClientSize(s_hwnd, &w, &h);
    if (s_swapDirty || g_d8.vsync != s_swapVsync || (w > 0 && h > 0 && (!s_swap || (unsigned)w != s_swapExt.width ||
                                                                         (unsigned)h != s_swapExt.height)))
        swapCreate();
    ta = s_st.on > 0 ? nowMs() : 0.0;
    if (s_swap && w > 0 && h > 0) {
        VKSTAGE("vulkan: vkAcquireNextImageKHR",
                r = vkAcquireNextImageKHR(s_dev, s_swap, UINT64_MAX, f->acquire, VK_NULL_HANDLE, &img));
        if (r == VK_SUCCESS || r == VK_SUBOPTIMAL_KHR)
            acquired = 1;
        if (r != VK_SUCCESS)
            s_swapDirty = 1;
    }
    if (s_st.on > 0)
        s_st.acqMs += nowMs() - ta;
    if (acquired) {                 /* the final image into the swapchain's (scaled when the window differs) */
        VkImageMemoryBarrier b;
        VkImageBlit bl;
        layout(&s_final, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL);
        memset(&b, 0, sizeof(b));
        b.sType = VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER;
        b.srcAccessMask = 0;
        b.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
        b.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.srcQueueFamilyIndex = b.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
        b.image = s_swapImg[img];
        b.subresourceRange.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        b.subresourceRange.levelCount = b.subresourceRange.layerCount = 1;
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, NULL, 0, NULL, 1,
                             &b);
        memset(&bl, 0, sizeof(bl));
        bl.srcSubresource.aspectMask = bl.dstSubresource.aspectMask = VK_IMAGE_ASPECT_COLOR_BIT;
        bl.srcSubresource.layerCount = bl.dstSubresource.layerCount = 1;
        bl.srcOffsets[1].x = s_final.w;
        bl.srcOffsets[1].y = s_final.h;
        bl.srcOffsets[1].z = 1;
        bl.dstOffsets[1].x = (int)s_swapExt.width;
        bl.dstOffsets[1].y = (int)s_swapExt.height;
        bl.dstOffsets[1].z = 1;
        vkCmdBlitImage(c, s_final.img, VK_IMAGE_LAYOUT_TRANSFER_SRC_OPTIMAL, s_swapImg[img],
                       VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &bl,
                       (unsigned)s_final.w == s_swapExt.width && (unsigned)s_final.h == s_swapExt.height
                           ? VK_FILTER_NEAREST : VK_FILTER_LINEAR);
        b.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
        b.dstAccessMask = 0;
        b.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
        b.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
        vkCmdPipelineBarrier(c, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, NULL, 0,
                             NULL, 1, &b);
    }
    vkEndCommandBuffer(c);
    memset(&si, 0, sizeof(si));
    si.sType = VK_STRUCTURE_TYPE_SUBMIT_INFO;
    si.commandBufferCount = 1;
    si.pCommandBuffers = &c;
    if (acquired) {
        si.waitSemaphoreCount = 1;
        si.pWaitSemaphores = &f->acquire;
        si.pWaitDstStageMask = &waitStage;
        si.signalSemaphoreCount = 1;
        si.pSignalSemaphores = &s_swapDone[img];
    }
    ta = s_st.on > 0 ? nowMs() : 0.0;
    VKSTAGE("vulkan: vkQueueSubmit (frame)", r = vkQueueSubmit(s_queue, 1, &si, f->fence));
    if (s_st.on > 0)
        s_st.subMs += nowMs() - ta;
    if (r != VK_SUCCESS) {
        static int said;
        if (!said++)
            logErr("vulkan: vkQueueSubmit failed (%d)", (int)r);
    }
    s_inFrame = 0;
    s_rendering = 0;
    s_frameNo++;
    if (s_st.on < 0) {
        s_st.on = envOn("RCCARSRE_VKSTATS");
    }
    if (s_st.on > 0 && ++s_st.frames >= 600) {
        double n = (double)s_st.frames;
        logMsg("vulkan stats (a frame): draws %.0f, pipeline binds %.1f, texture sets %.1f, scopes %.1f, layout "
               "barriers %.1f, buffer bytes copied %.0f, fence wait %.3f ms, pipelines made %.0f (total %d); prepare %.3f ms, "
               "present %.3f ms (acquire %.3f, submit %.3f, present %.3f); apply %.3f xform %.3f textures %.3f ubos %.3f",
               s_st.draws / n, s_st.pipes / n, s_st.sets / n, s_st.scopes / n, s_st.barriers / n, s_st.copied / n,
               s_st.fenceMs / n, s_st.pipeMade, s_nPipes, s_st.drawMs / n, s_st.presentMs / n, s_st.acqMs / n,
               s_st.subMs / n, s_st.presMs / n, s_st.applyMs / n, s_st.xfMs / n, s_st.texMs / n, s_st.uboMs / n);
        memset(&s_st, 0, sizeof(s_st));
        s_st.on = 1;
    }
    if (acquired) {
        memset(&pi, 0, sizeof(pi));
        pi.sType = VK_STRUCTURE_TYPE_PRESENT_INFO_KHR;
        pi.waitSemaphoreCount = 1;
        pi.pWaitSemaphores = &s_swapDone[img];
        pi.swapchainCount = 1;
        pi.pSwapchains = &s_swap;
        pi.pImageIndices = &img;
        ta = s_st.on > 0 ? nowMs() : 0.0;
        VKSTAGE("vulkan: vkQueuePresentKHR", r = vkQueuePresentKHR(s_queue, &pi));
        if (s_st.on > 0)
            s_st.presMs += nowMs() - ta;
        if (r == VK_ERROR_OUT_OF_DATE_KHR || r == VK_SUBOPTIMAL_KHR)
            s_swapDirty = 1;
    }
    if (s_st.on > 0)
        s_st.presentMs += nowMs() - tp0;
}

/* ---- VR is Direct3D 11 only ---- */

static int vkVrWorld(void)
{
    return 0;
}

static int vkVrEyeBegin(int eye, int w, int h)
{
    (void)eye, (void)w, (void)h;
    return 0;
}

static void vkVrEyeEnd(int eye)
{
    (void)eye;
}

const D8BACKEND g_d8vulkan = {
    "Vulkan", vkInit, vkTerm, vkCreateTex, vkCreateCubeTex, vkReleaseTex, vkDraw, vkClear, vkClearRect,
    vkBeginScene, vkPresent, vkSaveBackBuffer, vkCopyBackBuffer, vkCreateBuf, vkReleaseBuf, vkUnlockBuf, vkDrawPrim,
    vkDrawIndexedPrim, vkApplyViewport, vkShadowBegin, vkShadowLayer, vkShadowEnd, vkShadowExtraSize,
    vkShadowExtraLayer, vkShadowStats, vkShadowReady, vkShadowParams, vkSsaoBegin, vkSsaoApply, vkGpuTimer,
    vkPointLightsSet, vkPointLightDraw, vkPointLightShader, vkShaderRefresh, vkCreateRenderCube, vkCreateRenderTex,
    vkTargetBegin, vkTargetEnd, vkGenerateMips, vkWaterCapture, vkWaterBegin, vkWaterEnd, vkVrWorld, vkVrEyeBegin,
    vkVrEyeEnd, vkPostFx};
