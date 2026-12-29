/* VR through OpenXR (RcCarsRe.ini [VR] Vr=1, [Modern] before 2026-11-17; or the command line switch -vr; not in the original).
 *
 * The Khronos OpenXR loader (third_party\openxr, openxr_loader.dll next to the exe) is delay-loaded: without Vr=1 /
 * -vr nothing here runs, no OpenXR function is called and the DLL is never loaded. With it: the loader is loaded by
 * hand first (missing: a log line, the desktop as always), an instance with XR_KHR_D3D11_enable (and
 * XR_FB_display_refresh_rate when the runtime has it), the head-mounted system, its adapter for the Direct3D 11
 * device (d3d8emu.c d8Init), then the session with a LOCAL space (the poses) and a VIEW space (the head-locked HUD),
 * a swapchain per eye (the runtime's recommended size x VrFov / 100) and one quad swapchain of the game's
 * resolution (the HUD or the virtual screen). Any failure: a log line, everything released, the desktop mode.
 *
 * The frame (d3d8emu.c): d8BeginScene -> vrFrameBegin (xrWaitFrame paces the game: the headset's refresh is the
 * VR vsync; at most 120 frames a second, see below; xrBeginFrame; the eyes' poses and fields of view, the head's
 * pose), the scene per eye (gmscene.c), d8Present -> vrFrameEnd (the projection layer when both eyes were drawn, the
 * HUD / screen quad, xrEndFrame). gmwin.c takes the step of the predicted display times as the frame's measured time
 * while the session runs (the original's 51 / 49 smoothing and clamp unchanged) and leaves out its own pacing; the
 * desktop mirror is presented without a vsync wait.
 *
 * The rig ("seat"): the race camera's own pose every frame (carcam.c, the original follow camera: its position and
 * its rotation, pitch and roll included, with its own smoothing; it follows the car as on the desktop); the eye's
 * pose = the rig x the head's pose relative to the recentred pose (position and heading), so the head only looks
 * around on top of the moving rig. 1 real metre = 1 game metre (VR_WORLD_SCALE: the game's units are metres, the
 * camera follows 0.5 .. 1.5 m behind and 0.1 .. 1 m above the car by Settings\Camera.ini's sliders, zn 0.1 m, so
 * the RC cars keep their real toy size, seen from a crouch). Recentre: F8 (the game window in front) or both stick
 * clicks of pad 1 together (the head's offset reset: ahead is the camera's direction again); the runtime's own
 * recentre (a reference space change) too; the first pose of a session is the centre.
 *
 * Lifecycle: READY -> xrBeginSession, STOPPING -> xrEndSession (the desktop frame pacing comes back), EXITING / LOSS
 * PENDING / instance loss -> the session and the instance are released and the game goes on on the desktop (log).
 * Focus lost (FOCUSED -> VISIBLE / SYNCHRONIZED / STOPPING, e.g. the headset taken off or the runtime's menu) while
 * the race screen is on top: the pause menu as Esc would open it (not during the start's countdown script, not in a
 * demo race; retried until it can or the focus is back).
 *
 * Test aid (rebuild only): RCCARSRE_VRFAKE=1 (with Vr=1 / -vr) runs the whole VR path without a runtime: no OpenXR
 * call, a simulated headset (eyes 1248 x 1344, IPD 64 mm, Quest-like asymmetric fields of view), the runtime's
 * images are textures of our own, the frames are not paced; the desktop mirror (and so RCCARSRE_FRAMEDUMP) shows
 * the left eye with the HUD over it, RCCARSRE_VRFAKE=2 the right eye, =3 the whole HUD target with its band
 * (squeezed into the window). RCCARSRE_VRFAKE_YAW / _PITCH (degrees) turn
 * the simulated head (positive: to the right / up). */
#define COBJMACROS
#define XR_USE_PLATFORM_WIN32
#define XR_USE_GRAPHICS_API_D3D11
#include <windows.h>
#include <d3d11.h>
#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <openxr/openxr.h>
#include <openxr/openxr_platform.h>
#include "gm.h"
#include "gmp.h"
#include "modern.h"
#include "r3d_camera.h"
#include "gmview.h"
#include "race.h"
#include "racelogic.h"
#include "gamepad.h"
#include "vr.h"

#define MAX_IMG 8
#define HUD_DIST 1.8f               /* VrHud=camera: the HUD quad 1.8 m in front of the eyes (the user, 2026-11-15:
                                     * "a bit farther", its elements were crowded in the middle) */
#define HUD_SHARE 0.6f              /* .. as wide as 60 % of the headset's horizontal field of view (both eyes; 75 %
                                     * was too far out to the edges, the first 1 m / 0.95 m too central) */
#define HUD_MIN_DEG 45.0f           /* .. that angle kept within 45 .. 72 degrees */
#define HUD_MAX_DEG 72.0f
#define VR_CAM_UP 0.12f             /* the eyes this much (m) above the race camera, so the car sits below the
                                     * view's centre (the user, 2026-11-15: the car was right in the middle) */
#define RIG_JUMP 1.5f               /* the race camera moved farther in one frame (a reset to the track, a restart):
                                     * the head is recentred */
#define CARHUD_WIDTH 0.9f           /* VrHud=car: the panel's width (m) */
#define CARHUD_UP 0.45f             /* .. its centre above the car's centre of mass (m) */
#define CARHUD_AHEAD 0.5f           /* .. and ahead of it (m) */
#define SCREEN_DIST 1.6f            /* the menus' virtual screen: 1.6 m in front of the seat */
#define SCREEN_WIDTH 1.6f           /* .. 1.6 m wide (about 53 degrees) */
#define MAX_RATE 120.0f             /* at most 120 frames a second */

typedef struct SWAP {
    XrSwapchain sc;
    XrSwapchainImageD3D11KHR img[MAX_IMG];
    uint32_t n;
    int w, h;
    int acquired;
} SWAP;

static HMODULE s_loader;
static XrInstance s_inst = XR_NULL_HANDLE;
static XrSystemId s_sys = XR_NULL_SYSTEM_ID;
static XrSession s_sess = XR_NULL_HANDLE;
static XrSpace s_local = XR_NULL_HANDLE, s_viewSp = XR_NULL_HANDLE;
static XrSessionState s_state = XR_SESSION_STATE_UNKNOWN;
static XrEnvironmentBlendMode s_blend = XR_ENVIRONMENT_BLEND_MODE_OPAQUE;
static int s_running, s_dead, s_hasFbRate;
static int64_t s_format;
static SWAP s_eye[2], s_quad;
static int s_deskW, s_deskH;
static PFN_xrGetD3D11GraphicsRequirementsKHR s_getReq;
static PFN_xrEnumerateDisplayRefreshRatesFB s_enumRates;
static PFN_xrRequestDisplayRefreshRateFB s_reqRate;
static PFN_xrGetDisplayRefreshRateFB s_getRate;

/* the frame */
static XrFrameState s_fs;
static int s_frameOn, s_stereoOk, s_capOn;
static XrView s_views[2];
static XrFovf s_fov[2];             /* the narrowed fields of view (VrFov) the eyes were drawn with */
static XrTime s_lastPdt;
static double s_step;
static LARGE_INTEGER s_lastWait, s_qpcFreq;

/* the seat */
static XrPosef s_head;
static int s_headOk;
static XrVector3f s_baseP;
static XrQuaternionf s_baseQ = {0.0f, 0.0f, 0.0f, 1.0f};
static int s_baseOk, s_recentreReq;
static int s_menuOn;                /* the menu quad was shown last frame; its world-locked place */
static XrVector3f s_menuP;
static XrQuaternionf s_menuQ = {0.0f, 0.0f, 0.0f, 1.0f};
#define MENU_DIST 1.8f              /* the pause menu / results quad: 1.8 m ahead */
#define MENU_DEG 60.0f              /* .. 60 degrees wide */
static int s_wasStereo, s_rigOk;    /* the last frame was the race in stereo; s_rigPos is known */
static float s_rigPos[3];
static float s_gP[3], s_gR[3], s_gU[3] = {0.0f, 1.0f, 0.0f}, s_gF[3];    /* the game's seat frame this frame */
static int s_gOk;
static float s_gSign = 1.0f;          /* the camera's right row: +-(dir x up) */
static float s_carCom[3], s_carFwd[3];
static int s_carOk;

/* input and focus */
static int s_keyWas, s_padWas, s_pausePending, s_wasFocused;

/* the test aid RCCARSRE_VRFAKE (see the top) */
static int s_fake;
static ID3D11Texture2D *s_fakeTex[3];
static void fakeTerm(void);
static int fakeSession(struct ID3D11Device *dev, int deskW, int deskH);
static void fakeFrame(void);

static const char *xrStr(XrResult r)
{
    static char buf[XR_MAX_RESULT_STRING_SIZE];
    if (s_inst && xrResultToString(s_inst, r, buf) == XR_SUCCESS)
        return buf;
    _snprintf(buf, sizeof(buf), "%d", (int)r);
    buf[sizeof(buf) - 1] = 0;
    return buf;
}

/* ---- small vector / quaternion helpers (x, y, z, w) ---- */

static XrQuaternionf qMul(XrQuaternionf a, XrQuaternionf b)
{
    XrQuaternionf r;
    r.w = a.w * b.w - a.x * b.x - a.y * b.y - a.z * b.z;
    r.x = a.w * b.x + a.x * b.w + a.y * b.z - a.z * b.y;
    r.y = a.w * b.y - a.x * b.z + a.y * b.w + a.z * b.x;
    r.z = a.w * b.z + a.x * b.y - a.y * b.x + a.z * b.w;
    return r;
}

static XrQuaternionf qConj(XrQuaternionf a)
{
    a.x = -a.x, a.y = -a.y, a.z = -a.z;
    return a;
}

static XrVector3f qRot(XrQuaternionf q, XrVector3f v)
{
    XrVector3f t, r;
    t.x = 2.0f * (q.y * v.z - q.z * v.y);
    t.y = 2.0f * (q.z * v.x - q.x * v.z);
    t.z = 2.0f * (q.x * v.y - q.y * v.x);
    r.x = v.x + q.w * t.x + (q.y * t.z - q.z * t.y);
    r.y = v.y + q.w * t.y + (q.z * t.x - q.x * t.z);
    r.z = v.z + q.w * t.z + (q.x * t.y - q.y * t.x);
    return r;
}

static XrVector3f v3(float x, float y, float z)
{
    XrVector3f r;
    r.x = x, r.y = y, r.z = z;
    return r;
}

static void norm3(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-8f)
        v[0] /= l, v[1] /= l, v[2] /= l;
}

/* the rotation whose columns are the axes x, y, z (orthonormal, right-handed) */
static XrQuaternionf qFromAxes(XrVector3f x, XrVector3f y, XrVector3f z)
{
    XrQuaternionf q;
    float t = x.x + y.y + z.z, s;
    if (t > 0.0f) {
        s = sqrtf(t + 1.0f) * 2.0f;
        q.w = 0.25f * s;
        q.x = (y.z - z.y) / s;
        q.y = (z.x - x.z) / s;
        q.z = (x.y - y.x) / s;
    } else if (x.x > y.y && x.x > z.z) {
        s = sqrtf(1.0f + x.x - y.y - z.z) * 2.0f;
        q.w = (y.z - z.y) / s;
        q.x = 0.25f * s;
        q.y = (y.x + x.y) / s;
        q.z = (z.x + x.z) / s;
    } else if (y.y > z.z) {
        s = sqrtf(1.0f + y.y - x.x - z.z) * 2.0f;
        q.w = (z.x - x.z) / s;
        q.x = (y.x + x.y) / s;
        q.y = 0.25f * s;
        q.z = (z.y + y.z) / s;
    } else {
        s = sqrtf(1.0f + z.z - x.x - y.y) * 2.0f;
        q.w = (x.y - y.x) / s;
        q.x = (z.x + x.z) / s;
        q.y = (z.y + y.z) / s;
        q.z = 0.25f * s;
    }
    return q;
}

/* ---- the instance ---- */

static void releaseSwap(SWAP *s)
{
    if (s->sc != XR_NULL_HANDLE)
        xrDestroySwapchain(s->sc);
    memset(s, 0, sizeof(*s));
}

static void releaseSession(void)
{
    releaseSwap(&s_eye[0]);
    releaseSwap(&s_eye[1]);
    releaseSwap(&s_quad);
    if (s_local != XR_NULL_HANDLE)
        xrDestroySpace(s_local);
    if (s_viewSp != XR_NULL_HANDLE)
        xrDestroySpace(s_viewSp);
    s_local = s_viewSp = XR_NULL_HANDLE;
    if (s_sess != XR_NULL_HANDLE)
        xrDestroySession(s_sess);
    s_sess = XR_NULL_HANDLE;
    s_running = s_frameOn = s_stereoOk = 0;
    s_state = XR_SESSION_STATE_UNKNOWN;
}

void vrTerm(void)
{
    if (s_fake) {
        fakeTerm();
        return;
    }
    if (!s_inst)
        return;
    releaseSession();
    xrDestroyInstance(s_inst);
    s_inst = XR_NULL_HANDLE;
    s_sys = XR_NULL_SYSTEM_ID;
    logMsg("vr: OpenXR released");
}

/* everything released after a fatal runtime event: the game goes on on the desktop */
static void lost(const char *why)
{
    logMsg("vr: %s: VR off, the game goes on on the desktop", why);
    s_dead = 1;
    vrTerm();
}

int vrInstanceInit(LUID *luid, int *minLevel)
{
    XrInstanceCreateInfo ci;
    XrSystemGetInfo gi;
    XrGraphicsRequirementsD3D11KHR req;
    XrInstanceProperties ip;
    XrSystemProperties sp;
    XrExtensionProperties ext[128];
    const char *want[2];
    uint32_t n = 0, i, nWant = 0;
    int hasD3d = 0;
    XrResult r;
    char path[MAX_PATH], *slash;
    if (s_inst)
        vrTerm();
    s_dead = 0;
    if (GetEnvironmentVariableA("RCCARSRE_VRFAKE", path, sizeof(path)) && atoi(path) > 0) {
        s_fake = atoi(path);        /* (the test aid: no OpenXR call; the device on the default adapter) */
        *minLevel = 0;
        logMsg("vr: test aid RCCARSRE_VRFAKE=%i: a simulated headset, no OpenXR runtime", s_fake);
        return 2;
    }
    /* the loader next to the exe (delay-loaded: this is the first time it is touched) */
    GetModuleFileNameA(NULL, path, sizeof(path));
    path[sizeof(path) - 1] = 0;
    slash = strrchr(path, '\\');
    if (slash)
        lstrcpyA(slash + 1, "openxr_loader.dll");
    if (!s_loader)
        s_loader = LoadLibraryA(path);
    if (!s_loader)
        s_loader = LoadLibraryA("openxr_loader.dll");
    if (!s_loader) {
        logMsg("vr: openxr_loader.dll not found next to the exe: VR off, desktop mode");
        return 0;
    }
    r = xrEnumerateInstanceExtensionProperties(NULL, 0, &n, NULL);
    if (XR_FAILED(r)) {
        logMsg("vr: no OpenXR runtime (xrEnumerateInstanceExtensionProperties %d): VR off, desktop mode", (int)r);
        return 0;
    }
    if (n > 128)
        n = 128;
    for (i = 0; i < n; i++) {
        memset(&ext[i], 0, sizeof(ext[i]));
        ext[i].type = XR_TYPE_EXTENSION_PROPERTIES;
    }
    r = xrEnumerateInstanceExtensionProperties(NULL, n, &n, ext);
    if (XR_FAILED(r))
        n = 0;
    for (i = 0; i < n; i++) {
        if (!strcmp(ext[i].extensionName, XR_KHR_D3D11_ENABLE_EXTENSION_NAME))
            hasD3d = 1;
        if (!strcmp(ext[i].extensionName, XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME))
            s_hasFbRate = 1;
    }
    if (!hasD3d) {
        logMsg("vr: the OpenXR runtime has no XR_KHR_D3D11_enable: VR off, desktop mode");
        return 0;
    }
    want[nWant++] = XR_KHR_D3D11_ENABLE_EXTENSION_NAME;
    if (s_hasFbRate)
        want[nWant++] = XR_FB_DISPLAY_REFRESH_RATE_EXTENSION_NAME;
    memset(&ci, 0, sizeof(ci));
    ci.type = XR_TYPE_INSTANCE_CREATE_INFO;
    lstrcpynA(ci.applicationInfo.applicationName, "RC Cars (RcCarsRe)", XR_MAX_APPLICATION_NAME_SIZE);
    ci.applicationInfo.applicationVersion = 1;
    lstrcpynA(ci.applicationInfo.engineName, "RcCarsRe", XR_MAX_ENGINE_NAME_SIZE);
    ci.applicationInfo.engineVersion = 1;
    ci.applicationInfo.apiVersion = XR_API_VERSION_1_0;
    ci.enabledExtensionCount = nWant;
    ci.enabledExtensionNames = want;
    r = xrCreateInstance(&ci, &s_inst);
    if (XR_FAILED(r)) {
        s_inst = XR_NULL_HANDLE;
        logMsg("vr: xrCreateInstance failed (%d): no OpenXR runtime available, VR off, desktop mode", (int)r);
        return 0;
    }
    memset(&ip, 0, sizeof(ip));
    ip.type = XR_TYPE_INSTANCE_PROPERTIES;
    if (XR_SUCCEEDED(xrGetInstanceProperties(s_inst, &ip)))
        logMsg("vr: OpenXR runtime %s %u.%u.%u", ip.runtimeName, (unsigned)XR_VERSION_MAJOR(ip.runtimeVersion),
               (unsigned)XR_VERSION_MINOR(ip.runtimeVersion), (unsigned)XR_VERSION_PATCH(ip.runtimeVersion));
    memset(&gi, 0, sizeof(gi));
    gi.type = XR_TYPE_SYSTEM_GET_INFO;
    gi.formFactor = XR_FORM_FACTOR_HEAD_MOUNTED_DISPLAY;
    r = xrGetSystem(s_inst, &gi, &s_sys);
    if (XR_FAILED(r)) {
        logMsg("vr: no headset (xrGetSystem: %s): VR off, desktop mode", xrStr(r));
        vrTerm();
        return 0;
    }
    memset(&sp, 0, sizeof(sp));
    sp.type = XR_TYPE_SYSTEM_PROPERTIES;
    if (XR_SUCCEEDED(xrGetSystemProperties(s_inst, s_sys, &sp)))
        logMsg("vr: headset %s (vendor 0x%x), at most %u x %u per eye", sp.systemName, (unsigned)sp.vendorId,
               (unsigned)sp.graphicsProperties.maxSwapchainImageWidth,
               (unsigned)sp.graphicsProperties.maxSwapchainImageHeight);
    if (XR_FAILED(xrGetInstanceProcAddr(s_inst, "xrGetD3D11GraphicsRequirementsKHR", (PFN_xrVoidFunction *)&s_getReq)) ||
        !s_getReq) {
        logMsg("vr: no xrGetD3D11GraphicsRequirementsKHR: VR off, desktop mode");
        vrTerm();
        return 0;
    }
    if (s_hasFbRate) {
        xrGetInstanceProcAddr(s_inst, "xrEnumerateDisplayRefreshRatesFB", (PFN_xrVoidFunction *)&s_enumRates);
        xrGetInstanceProcAddr(s_inst, "xrRequestDisplayRefreshRateFB", (PFN_xrVoidFunction *)&s_reqRate);
        xrGetInstanceProcAddr(s_inst, "xrGetDisplayRefreshRateFB", (PFN_xrVoidFunction *)&s_getRate);
    }
    memset(&req, 0, sizeof(req));
    req.type = XR_TYPE_GRAPHICS_REQUIREMENTS_D3D11_KHR;
    r = s_getReq(s_inst, s_sys, &req);
    if (XR_FAILED(r)) {
        logMsg("vr: xrGetD3D11GraphicsRequirementsKHR failed (%s): VR off, desktop mode", xrStr(r));
        vrTerm();
        return 0;
    }
    *luid = req.adapterLuid;
    *minLevel = (int)req.minFeatureLevel;
    logMsg("vr: the runtime's adapter LUID %08lx:%08lx, feature level at least 0x%x", (unsigned long)luid->HighPart,
           (unsigned long)luid->LowPart, (unsigned)req.minFeatureLevel);
    return 1;
}

static int makeSwap(SWAP *s, int w, int h)
{
    XrSwapchainCreateInfo ci;
    uint32_t i;
    XrResult r;
    memset(s, 0, sizeof(*s));
    memset(&ci, 0, sizeof(ci));
    ci.type = XR_TYPE_SWAPCHAIN_CREATE_INFO;
    ci.usageFlags = XR_SWAPCHAIN_USAGE_COLOR_ATTACHMENT_BIT | XR_SWAPCHAIN_USAGE_SAMPLED_BIT;
    ci.format = s_format;
    ci.sampleCount = 1;
    ci.width = (uint32_t)w;
    ci.height = (uint32_t)h;
    ci.faceCount = 1;
    ci.arraySize = 1;
    ci.mipCount = 1;
    r = xrCreateSwapchain(s_sess, &ci, &s->sc);
    if (XR_FAILED(r)) {
        logMsg("vr: xrCreateSwapchain %i x %i failed (%s)", w, h, xrStr(r));
        s->sc = XR_NULL_HANDLE;
        return 0;
    }
    for (i = 0; i < MAX_IMG; i++)
        s->img[i].type = XR_TYPE_SWAPCHAIN_IMAGE_D3D11_KHR;
    r = xrEnumerateSwapchainImages(s->sc, MAX_IMG, &s->n, (XrSwapchainImageBaseHeader *)s->img);
    if (XR_FAILED(r) || !s->n) {
        logMsg("vr: xrEnumerateSwapchainImages failed (%s)", xrStr(r));
        return 0;
    }
    s->w = w;
    s->h = h;
    return 1;
}

int vrSessionInit(struct ID3D11Device *dev, int deskW, int deskH)
{
    XrGraphicsBindingD3D11KHR gb;
    XrSessionCreateInfo si;
    XrReferenceSpaceCreateInfo rs;
    XrViewConfigurationView vcv[2];
    XrEnvironmentBlendMode modes[8];
    int64_t fmts[64];
    static const int64_t pref[] = {DXGI_FORMAT_B8G8R8A8_UNORM_SRGB, DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,
                                   DXGI_FORMAT_B8G8R8A8_UNORM, DXGI_FORMAT_R8G8B8A8_UNORM};
    uint32_t n = 0, i, k;
    int fov = g_modern.vrFov, w, h;
    XrResult r;
    if (s_fake)
        return fakeSession(dev, deskW, deskH);
    if (!s_inst || !dev)
        return 0;
    QueryPerformanceFrequency(&s_qpcFreq);
    memset(&gb, 0, sizeof(gb));
    gb.type = XR_TYPE_GRAPHICS_BINDING_D3D11_KHR;
    gb.device = (ID3D11Device *)dev;
    memset(&si, 0, sizeof(si));
    si.type = XR_TYPE_SESSION_CREATE_INFO;
    si.next = &gb;
    si.systemId = s_sys;
    r = xrCreateSession(s_inst, &si, &s_sess);
    if (XR_FAILED(r)) {
        s_sess = XR_NULL_HANDLE;
        logMsg("vr: xrCreateSession failed (%s): VR off, desktop mode", xrStr(r));
        vrTerm();
        return 0;
    }
    memset(&rs, 0, sizeof(rs));
    rs.type = XR_TYPE_REFERENCE_SPACE_CREATE_INFO;
    rs.poseInReferenceSpace.orientation.w = 1.0f;
    rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_LOCAL;
    r = xrCreateReferenceSpace(s_sess, &rs, &s_local);
    if (XR_SUCCEEDED(r)) {
        rs.referenceSpaceType = XR_REFERENCE_SPACE_TYPE_VIEW;
        r = xrCreateReferenceSpace(s_sess, &rs, &s_viewSp);
    }
    if (XR_FAILED(r)) {
        logMsg("vr: xrCreateReferenceSpace failed (%s): VR off, desktop mode", xrStr(r));
        vrTerm();
        return 0;
    }
    memset(vcv, 0, sizeof(vcv));
    vcv[0].type = vcv[1].type = XR_TYPE_VIEW_CONFIGURATION_VIEW;
    r = xrEnumerateViewConfigurationViews(s_inst, s_sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 2, &n, vcv);
    if (XR_FAILED(r) || n != 2) {
        logMsg("vr: no stereo view configuration (%s): VR off, desktop mode", xrStr(r));
        vrTerm();
        return 0;
    }
    n = 0;
    if (XR_SUCCEEDED(xrEnumerateEnvironmentBlendModes(s_inst, s_sys, XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO, 8, &n,
                                                      modes)) && n)
        s_blend = modes[0];
    n = 0;
    r = xrEnumerateSwapchainFormats(s_sess, 64, &n, fmts);
    s_format = 0;
    for (k = 0; k < sizeof(pref) / sizeof(pref[0]) && !s_format; k++)
        for (i = 0; XR_SUCCEEDED(r) && i < n; i++)
            if (fmts[i] == pref[k]) {
                s_format = pref[k];
                break;
            }
    if (!s_format) {
        logMsg("vr: no 8-bit RGBA swapchain format: VR off, desktop mode");
        vrTerm();
        return 0;
    }
    if (fov < 30)
        fov = 30;
    if (fov > 100)
        fov = 100;
    /* VrFov narrows the field of view's tangents: the image shrinks by the same share at the same pixel density */
    for (k = 0; k < 2; k++) {
        w = (int)((float)vcv[k].recommendedImageRectWidth * (float)fov / 100.0f + 0.5f);
        h = (int)((float)vcv[k].recommendedImageRectHeight * (float)fov / 100.0f + 0.5f);
        if (w < 64)
            w = 64;
        if (h < 64)
            h = 64;
        if (w > (int)vcv[k].maxImageRectWidth)
            w = (int)vcv[k].maxImageRectWidth;
        if (h > (int)vcv[k].maxImageRectHeight)
            h = (int)vcv[k].maxImageRectHeight;
        if (!makeSwap(&s_eye[k], w, h)) {
            logMsg("vr: no eye swapchain: VR off, desktop mode");
            vrTerm();
            return 0;
        }
    }
    s_deskW = deskW;
    s_deskH = deskH;
    if (!makeSwap(&s_quad, deskW, VR_HUD_H(deskH))) {     /* (the HUD's band under the screen) */
        logMsg("vr: no quad swapchain: VR off, desktop mode");
        vrTerm();
        return 0;
    }
    logMsg("vr: session created: eyes %i x %i (recommended %u x %u, VrFov %i %%), quad %i x %i, format %d, %u "
           "images, blend mode %d, VrHud=%s", s_eye[0].w, s_eye[0].h, (unsigned)vcv[0].recommendedImageRectWidth,
           (unsigned)vcv[0].recommendedImageRectHeight, fov, deskW, deskH, (int)s_format, (unsigned)s_eye[0].n,
           (int)s_blend, g_modern.vrHud == VRHUD_CAR ? "car" : "camera");
    s_baseOk = 0;
    s_lastPdt = 0;
    s_step = 0.0;
    vrPoll();                       /* (the READY event usually comes at once) */
    return 1;
}

int vrRunning(void)
{
    return s_fake || (s_inst && s_sess && s_running);
}

int vrMirrorEye(void)
{
    return s_fake == 2 ? 1 : 0;
}

int vrMirrorBand(void)
{
    return s_fake == 3;
}

double vrFrameStep(void)
{
    return vrRunning() ? s_step : 0.0;
}

void vrRecentre(void)
{
    s_recentreReq = 1;
}

/* the display's refresh at most 120 Hz (XR_FB_display_refresh_rate); else the frames are capped in vrFrameBegin */
static void refreshRate(void)
{
    float cur = 0.0f, rates[32], best = 0.0f;
    uint32_t n = 0, i;
    if (!s_hasFbRate || !s_getRate || !s_enumRates || !s_reqRate)
        return;
    if (XR_FAILED(s_getRate(s_sess, &cur)))
        return;
    logMsg("vr: display refresh %.1f Hz", (double)cur);
    if (cur <= MAX_RATE + 0.5f)
        return;
    if (XR_FAILED(s_enumRates(s_sess, 32, &n, rates)))
        return;
    for (i = 0; i < n; i++)
        if (rates[i] <= MAX_RATE + 0.5f && rates[i] > best)
            best = rates[i];
    if (best > 0.0f && XR_SUCCEEDED(s_reqRate(s_sess, best)))
        logMsg("vr: display refresh %.1f Hz requested (at most %.0f fps)", (double)best, (double)MAX_RATE);
}

/* the pause menu as the race screen's Esc opens it (racescr.c 0x8c), when it can */
static void pauseRace(void)
{
    GMPGROUP *g = gmpGetTopScreen();
    if (!g || !g->addr || g->addr->proc != raceScreenProc) {
        s_pausePending = 0;             /* not in a race (a menu, the results, the pause menu itself) */
        return;
    }
    if (gmpFindAddress(GMP_ID_STA, 0) || (g_gameFlags & 0x200) || raceScriptRunning())
        return;                         /* the start's countdown or a demo: again in the next frames */
    s_pausePending = 0;
    if (racePauseIsQuick())
        return;
    logMsg("vr: the headset's focus is lost: the pause menu");
    racePauseOpen();
}

static void stateChanged(XrSessionState st)
{
    static const char *const names[] = {"unknown", "idle", "ready", "synchronized", "visible", "focused",
                                        "stopping", "loss pending", "exiting"};
    XrSessionBeginInfo bi;
    XrResult r;
    int focused = st == XR_SESSION_STATE_FOCUSED;
    logMsg("vr: session state %s", (unsigned)st < 9 ? names[st] : "?");
    if (s_wasFocused && !focused)
        s_pausePending = 1;
    if (focused && !s_wasFocused && g_hWnd && GetForegroundWindow() != g_hWnd) {
        /* the keyboard reaches only the window in front (gminput.c reads its key messages): the game's window to the
         * front when the headset gives the game its focus (Windows may refuse: then click the window once) */
        BOOL ok = SetForegroundWindow(g_hWnd);
        logMsg("vr: the game's window %s to the front for the keyboard", ok ? "brought" : "could not be brought");
    }
    if (focused)
        s_pausePending = 0;
    s_wasFocused = focused;
    s_state = st;
    switch (st) {
    case XR_SESSION_STATE_READY:
        memset(&bi, 0, sizeof(bi));
        bi.type = XR_TYPE_SESSION_BEGIN_INFO;
        bi.primaryViewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
        r = xrBeginSession(s_sess, &bi);
        if (XR_SUCCEEDED(r)) {
            s_running = 1;
            s_baseOk = 0;               /* the first pose of the session is the centre */
            s_lastPdt = 0;
            logMsg("vr: session running (the headset paces the frames)");
            refreshRate();
        } else
            logMsg("vr: xrBeginSession failed (%s)", xrStr(r));
        break;
    case XR_SESSION_STATE_STOPPING:
        if (s_running) {
            xrEndSession(s_sess);
            s_running = 0;
            s_frameOn = 0;
            logMsg("vr: session stopped (desktop frame pacing)");
        }
        break;
    case XR_SESSION_STATE_EXITING:
        lost("the runtime ends the session");
        break;
    case XR_SESSION_STATE_LOSS_PENDING:
        lost("the session is lost (headset or runtime gone)");
        break;
    default:
        break;
    }
}

void vrPoll(void)
{
    XrEventDataBuffer ev;
    int guard = 0, key, pad;
    if (!s_inst && !s_fake)
        return;
    for (; s_inst;) {
        XrResult r;
        if (++guard > 64 || !s_inst)
            break;
        memset(&ev, 0, sizeof(ev));
        ev.type = XR_TYPE_EVENT_DATA_BUFFER;
        r = xrPollEvent(s_inst, &ev);
        if (r != XR_SUCCESS)
            break;
        switch (ev.type) {
        case XR_TYPE_EVENT_DATA_SESSION_STATE_CHANGED:
            stateChanged(((XrEventDataSessionStateChanged *)&ev)->state);
            break;
        case XR_TYPE_EVENT_DATA_INSTANCE_LOSS_PENDING:
            lost("the OpenXR instance is lost (the runtime closes)");
            return;
        case XR_TYPE_EVENT_DATA_REFERENCE_SPACE_CHANGE_PENDING:
            s_recentreReq = 1;          /* the runtime's own recentre: ours follows */
            break;
        default:
            break;
        }
    }
    if (!s_fake && (!s_inst || !s_sess))
        return;
    /* recentre: F8 (the game's window in front) or pad 1's two stick clicks together */
    key = GetForegroundWindow() == g_hWnd && (GetAsyncKeyState(VK_F8) & 0x8000) != 0;
    pad = (padButtonsHeld(0) & (PADB_LS | PADB_RS)) == (PADB_LS | PADB_RS);
    if ((key && !s_keyWas) || (pad && !s_padWas)) {
        s_recentreReq = 1;
        logMsg("vr: recentre (%s)", key ? "F8" : "pad");
    }
    s_keyWas = key;
    s_padWas = pad;
    if (s_pausePending)
        pauseRace();
}

/* the base: the head's position and heading now */
static void recentre(void)
{
    XrVector3f f = qRot(s_head.orientation, v3(0.0f, 0.0f, -1.0f));
    float a = atan2f(-f.x, -f.z);
    s_baseP = s_head.position;
    s_baseQ.x = 0.0f;
    s_baseQ.y = sinf(a * 0.5f);
    s_baseQ.z = 0.0f;
    s_baseQ.w = cosf(a * 0.5f);
    s_baseOk = 1;
    s_recentreReq = 0;
}

void vrFrameBegin(void)
{
    XrFrameWaitInfo wi;
    XrFrameBeginInfo bi;
    XrViewLocateInfo li;
    XrViewState vs;
    XrSpaceLocation loc;
    uint32_t n = 0;
    XrResult r;
    int k;
    if (!vrRunning() || s_frameOn)
        return;
    if (s_fake) {
        fakeFrame();
        return;
    }
    if (s_capOn && s_lastWait.QuadPart) {   /* above 120 Hz without XR_FB_display_refresh_rate: 120 at the most */
        LARGE_INTEGER now, due;
        due.QuadPart = s_lastWait.QuadPart + (LONGLONG)((double)s_qpcFreq.QuadPart / MAX_RATE);
        for (;;) {
            QueryPerformanceCounter(&now);
            if (now.QuadPart >= due.QuadPart)
                break;
            if ((due.QuadPart - now.QuadPart) * 1000 / s_qpcFreq.QuadPart >= 2)
                Sleep(1);
            else
                YieldProcessor();
        }
    }
    memset(&wi, 0, sizeof(wi));
    wi.type = XR_TYPE_FRAME_WAIT_INFO;
    memset(&s_fs, 0, sizeof(s_fs));
    s_fs.type = XR_TYPE_FRAME_STATE;
    r = xrWaitFrame(s_sess, &wi, &s_fs);
    QueryPerformanceCounter(&s_lastWait);
    if (XR_FAILED(r)) {
        logMsg("vr: xrWaitFrame failed (%s)", xrStr(r));
        if (r == XR_ERROR_SESSION_LOST || r == XR_ERROR_INSTANCE_LOST)
            lost("xrWaitFrame: the session is lost");
        return;
    }
    memset(&bi, 0, sizeof(bi));
    bi.type = XR_TYPE_FRAME_BEGIN_INFO;
    r = xrBeginFrame(s_sess, &bi);
    if (XR_FAILED(r)) {
        logMsg("vr: xrBeginFrame failed (%s)", xrStr(r));
        return;
    }
    s_frameOn = 1;
    s_capOn = s_fs.predictedDisplayPeriod > 0 && (double)s_fs.predictedDisplayPeriod < 1e9 / (MAX_RATE + 1.0);
    if (s_lastPdt && s_fs.predictedDisplayTime > s_lastPdt)
        s_step = (double)(s_fs.predictedDisplayTime - s_lastPdt) * 1e-9;
    else
        s_step = (double)s_fs.predictedDisplayPeriod * 1e-9;
    s_lastPdt = s_fs.predictedDisplayTime;
    s_stereoOk = 0;
    s_gOk = 0;
    s_carOk = 0;
    if (!s_fs.shouldRender)
        return;
    memset(&loc, 0, sizeof(loc));
    loc.type = XR_TYPE_SPACE_LOCATION;
    if (XR_SUCCEEDED(xrLocateSpace(s_viewSp, s_local, s_fs.predictedDisplayTime, &loc)) &&
        (loc.locationFlags & XR_SPACE_LOCATION_ORIENTATION_VALID_BIT)) {
        if (!(loc.locationFlags & XR_SPACE_LOCATION_POSITION_VALID_BIT))
            loc.pose.position = s_headOk ? s_head.position : v3(0.0f, 0.0f, 0.0f);
        s_head = loc.pose;
        s_headOk = 1;
        if (!s_baseOk || s_recentreReq)
            recentre();
    }
    memset(&li, 0, sizeof(li));
    li.type = XR_TYPE_VIEW_LOCATE_INFO;
    li.viewConfigurationType = XR_VIEW_CONFIGURATION_TYPE_PRIMARY_STEREO;
    li.displayTime = s_fs.predictedDisplayTime;
    li.space = s_local;
    memset(&vs, 0, sizeof(vs));
    vs.type = XR_TYPE_VIEW_STATE;
    memset(s_views, 0, sizeof(s_views));
    s_views[0].type = s_views[1].type = XR_TYPE_VIEW;
    r = xrLocateViews(s_sess, &li, &vs, 2, &n, s_views);
    if (XR_SUCCEEDED(r) && n == 2 && (vs.viewStateFlags & XR_VIEW_STATE_ORIENTATION_VALID_BIT) && s_baseOk) {
        float p = (float)(g_modern.vrFov < 30 ? 30 : g_modern.vrFov > 100 ? 100 : g_modern.vrFov) / 100.0f;
        for (k = 0; k < 2; k++) {       /* the narrowed field of view: the tangents x VrFov / 100 */
            s_fov[k].angleLeft = atanf(tanf(s_views[k].fov.angleLeft) * p);
            s_fov[k].angleRight = atanf(tanf(s_views[k].fov.angleRight) * p);
            s_fov[k].angleUp = atanf(tanf(s_views[k].fov.angleUp) * p);
            s_fov[k].angleDown = atanf(tanf(s_views[k].fov.angleDown) * p);
        }
        s_stereoOk = 1;
    }
}

int vrFrameShouldRender(void)
{
    return s_frameOn && s_fs.shouldRender;
}

int vrFrameStereoOk(void)
{
    return vrFrameShouldRender() && s_stereoOk && (s_fake || (s_eye[0].sc && s_eye[1].sc));
}

float vrVignette(void)
{
    return g_modern.vrFov < 100 ? 0.08f : 0.0f;
}

/* an XR direction into the game's seat frame (x: right, y: up, -z: ahead) */
static void mapDir(XrVector3f v, float *out)
{
    int k;
    for (k = 0; k < 3; k++)
        out[k] = v.x * s_gR[k] + v.y * s_gU[k] - v.z * s_gF[k];
}

/* a game point / direction into the XR LOCAL space through the seat */
static XrVector3f toLocal(const float *g, int point)
{
    float d[3];
    XrVector3f r;
    int k;
    for (k = 0; k < 3; k++)
        d[k] = g[k] - (point ? s_gP[k] : 0.0f);
    r.x = (d[0] * s_gR[0] + d[1] * s_gR[1] + d[2] * s_gR[2]) / (point ? VR_WORLD_SCALE : 1.0f);
    r.y = (d[0] * s_gU[0] + d[1] * s_gU[1] + d[2] * s_gU[2]) / (point ? VR_WORLD_SCALE : 1.0f);
    r.z = -(d[0] * s_gF[0] + d[1] * s_gF[1] + d[2] * s_gF[2]) / (point ? VR_WORLD_SCALE : 1.0f);
    r = qRot(s_baseQ, r);
    if (point) {
        r.x += s_baseP.x;
        r.y += s_baseP.y;
        r.z += s_baseP.z;
    }
    return r;
}

/* the rig from the view's camera: its point and its rows as they are */
static int seatFrame(const R3D_CAMERA *base)
{
    float c[3];
    int k;
    /* the rig: the race camera's own pose this frame (its position and its rotation, pitch and roll included, as
     * the original follow camera smooths them; the user's choice 2026-11-15): right, up and dir rows */
    for (k = 0; k < 3; k++) {
        s_gR[k] = base->world[k];
        s_gU[k] = base->world[4 + k];
        s_gF[k] = base->world[8 + k];
        s_gP[k] = base->world[12 + k];
    }
    norm3(s_gR);
    norm3(s_gU);
    norm3(s_gF);
    /* the rows' handedness: right = s x (dir x up) */
    c[0] = s_gF[1] * s_gU[2] - s_gF[2] * s_gU[1];
    c[1] = s_gF[2] * s_gU[0] - s_gF[0] * s_gU[2];
    c[2] = s_gF[0] * s_gU[1] - s_gF[1] * s_gU[0];
    s_gSign = c[0] * s_gR[0] + c[1] * s_gR[1] + c[2] * s_gR[2] < 0.0f ? -1.0f : 1.0f;
    s_gOk = 1;
    return 1;
}

int vrEyeSetup(int eye, R3D_CAMERA *cam, const R3D_CAMERA *base, int *w, int *h)
{
    XrQuaternionf dq, ib;
    XrVector3f dp;
    float r[3], u[3], f[3], p[3], n, tl, tr, tu, td, ax, ay;
    int k;
    if (eye < 0 || eye > 1 || !vrFrameStereoOk() || !seatFrame(base))
        return 0;
    if (eye == 0) {                 /* the eyes' midpoint on the race camera: recentred (yaw and position) when the
                                     * race view starts (also after the pause / results) and when the camera jumps */
        float dx = s_gP[0] - s_rigPos[0], dy = s_gP[1] - s_rigPos[1], dz = s_gP[2] - s_rigPos[2];
        int jump = s_rigOk && dx * dx + dy * dy + dz * dz > RIG_JUMP * RIG_JUMP;
        if ((!s_wasStereo || jump) && s_headOk) {
            recentre();
            logMsg("vr: recentred (%s)", jump ? "the race camera jumped" : "the race view starts");
        }
        s_rigPos[0] = s_gP[0], s_rigPos[1] = s_gP[1], s_rigPos[2] = s_gP[2];
        s_rigOk = 1;
    }
    ib = qConj(s_baseQ);
    dq = qMul(ib, s_views[eye].pose.orientation);
    dp = v3(s_views[eye].pose.position.x - s_baseP.x, s_views[eye].pose.position.y - s_baseP.y,
            s_views[eye].pose.position.z - s_baseP.z);
    dp = qRot(ib, dp);
    mapDir(qRot(dq, v3(1.0f, 0.0f, 0.0f)), r);
    mapDir(qRot(dq, v3(0.0f, 1.0f, 0.0f)), u);
    mapDir(qRot(dq, v3(0.0f, 0.0f, -1.0f)), f);
    mapDir(dp, p);
    *cam = *base;
    for (k = 0; k < 3; k++) {
        cam->world[k] = r[k];
        cam->world[4 + k] = u[k];
        cam->world[8 + k] = f[k];
        cam->world[12 + k] = s_gP[k] + p[k] * VR_WORLD_SCALE + (k == 1 ? VR_CAM_UP : 0.0f);
    }
    cam->world[3] = cam->world[7] = cam->world[11] = 0.0f;
    cam->world[15] = 1.0f;
    camUpdate(cam);
    n = base->nearZ > 1e-4f ? base->nearZ : 0.1f;
    tl = tanf(s_fov[eye].angleLeft);
    tr = tanf(s_fov[eye].angleRight);
    tu = tanf(s_fov[eye].angleUp);
    td = tanf(s_fov[eye].angleDown);
    *w = s_eye[eye].w;
    *h = s_eye[eye].h;
    cam->nearZ = n;
    camSetViewport(cam, 0.0f, 0.0f, (float)*w, (float)*h);
    camSetWindow(cam, tl * n, td * n, (tr - tl) * n, (tu - td) * n);
    /* the symmetric angles that hold the eye's frustum (the sphere culling of rend.c) */
    ax = atanf(fabsf(tl) > fabsf(tr) ? fabsf(tl) : fabsf(tr));
    ay = atanf(fabsf(td) > fabsf(tu) ? fabsf(td) : fabsf(tu));
    cam->fovX = 2.0f * ax;
    cam->fovY = 2.0f * ay;
    cam->sinHalfX = sinf(ax), cam->cosHalfX = cosf(ax);
    cam->sinHalfY = sinf(ay), cam->cosHalfY = cosf(ay);
    cam->flags |= CAMF_OFFCENTER;
    return 1;
}

static ID3D11Texture2D *acquire(SWAP *s)
{
    XrSwapchainImageAcquireInfo ai;
    XrSwapchainImageWaitInfo wi;
    uint32_t idx = 0;
    if ((!s->sc && !s_fake) || s->acquired)
        return NULL;
    if (s_fake) {
        s->acquired = 1;
        return s->img[0].texture;
    }
    memset(&ai, 0, sizeof(ai));
    ai.type = XR_TYPE_SWAPCHAIN_IMAGE_ACQUIRE_INFO;
    if (XR_FAILED(xrAcquireSwapchainImage(s->sc, &ai, &idx)) || idx >= s->n)
        return NULL;
    memset(&wi, 0, sizeof(wi));
    wi.type = XR_TYPE_SWAPCHAIN_IMAGE_WAIT_INFO;
    wi.timeout = XR_INFINITE_DURATION;
    s->acquired = 1;
    if (XR_FAILED(xrWaitSwapchainImage(s->sc, &wi)))
        return NULL;
    return s->img[idx].texture;
}

static void release(SWAP *s)
{
    XrSwapchainImageReleaseInfo ri;
    if ((!s->sc && !s_fake) || !s->acquired)
        return;
    if (s_fake) {
        s->acquired = 0;
        return;
    }
    memset(&ri, 0, sizeof(ri));
    ri.type = XR_TYPE_SWAPCHAIN_IMAGE_RELEASE_INFO;
    xrReleaseSwapchainImage(s->sc, &ri);
    s->acquired = 0;
}

struct ID3D11Texture2D *vrEyeImage(int eye)
{
    return eye >= 0 && eye <= 1 && s_frameOn ? acquire(&s_eye[eye]) : NULL;
}

void vrEyeRelease(int eye)
{
    if (eye >= 0 && eye <= 1)
        release(&s_eye[eye]);
}

struct ID3D11Texture2D *vrQuadImage(void)
{
    return s_frameOn ? acquire(&s_quad) : NULL;
}

void vrQuadRelease(void)
{
    release(&s_quad);
}

void vrNoteCar(const R3D_CAMERA *cam, const float *com, const float *matrix)
{
    if (!s_frameOn || !cam || cam != viewGet(0) || !com || !matrix)
        return;
    s_carCom[0] = com[0], s_carCom[1] = com[1], s_carCom[2] = com[2];
    s_carFwd[0] = matrix[8], s_carFwd[1] = 0.0f, s_carFwd[2] = matrix[10];
    if (s_carFwd[0] * s_carFwd[0] + s_carFwd[2] * s_carFwd[2] < 1e-6f)
        return;
    norm3(s_carFwd);
    s_carOk = 1;
}

/* the HUD panel over the car (VrHud=car): 0 when the car or the seat is not known this frame */
static int carPanel(XrPosef *pose)
{
    float c[3], rc[3], up[3], l;
    XrVector3f x, y, z;
    int k;
    if (!s_carOk || !s_gOk)
        return 0;
    for (k = 0; k < 3; k++)         /* above the car (world up) and ahead of it */
        c[k] = s_carCom[k] + (k == 1 ? CARHUD_UP : 0.0f) + s_carFwd[k] * CARHUD_AHEAD;
    /* the car's right as seen from behind, with the rig's handedness (its right row is s x (dir x up)) */
    rc[0] = -s_carFwd[2] * s_gSign, rc[1] = 0.0f, rc[2] = s_carFwd[0] * s_gSign;
    up[0] = 0.0f, up[1] = 1.0f, up[2] = 0.0f;
    pose->position = toLocal(c, 1);
    x = toLocal(rc, 0);             /* the panel upright in the world, square to the car */
    y = toLocal(up, 0);
    l = x.x * y.x + x.y * y.y + x.z * y.z;
    x.x -= l * y.x, x.y -= l * y.y, x.z -= l * y.z;
    l = sqrtf(x.x * x.x + x.y * x.y + x.z * x.z);
    if (l < 1e-6f)
        return 0;
    x.x /= l, x.y /= l, x.z /= l;
    z.x = x.y * y.z - x.z * y.y;
    z.y = x.z * y.x - x.x * y.z;
    z.z = x.x * y.y - x.y * y.x;
    pose->orientation = qFromAxes(x, y, z);
    return 1;
}

void vrFrameEnd(int stereo, int quad)
{
    XrCompositionLayerProjectionView pv[2];
    XrCompositionLayerProjection pl;
    XrCompositionLayerQuad ql;
    const XrCompositionLayerBaseHeader *layers[2];
    XrFrameEndInfo ei;
    XrResult r;
    int k, nl = 0;
    if (!s_frameOn)
        return;
    s_frameOn = 0;
    s_wasStereo = s_fs.shouldRender && stereo && s_stereoOk;
    release(&s_eye[0]);
    release(&s_eye[1]);
    release(&s_quad);
    if (s_fake) {                   /* (the test aid: the layers are not shown anywhere) */
        static int lastStereo = -1, lastQuad = -1;
        if (stereo != lastStereo || quad != lastQuad)
            logMsg("vr: test aid: frame %s, quad %s", stereo ? "stereo" : "flat",
                   quad == VRQUAD_HUD ? "HUD" : quad == VRQUAD_SCREEN ? "screen" : quad == VRQUAD_MENU ? "menu" :
                   "none");
        lastStereo = stereo;
        lastQuad = quad;
        return;
    }
    if (s_fs.shouldRender && stereo && s_stereoOk) {
        memset(pv, 0, sizeof(pv));
        for (k = 0; k < 2; k++) {
            pv[k].type = XR_TYPE_COMPOSITION_LAYER_PROJECTION_VIEW;
            pv[k].pose = s_views[k].pose;
            pv[k].fov = s_fov[k];
            pv[k].subImage.swapchain = s_eye[k].sc;
            pv[k].subImage.imageRect.extent.width = s_eye[k].w;
            pv[k].subImage.imageRect.extent.height = s_eye[k].h;
        }
        memset(&pl, 0, sizeof(pl));
        pl.type = XR_TYPE_COMPOSITION_LAYER_PROJECTION;
        pl.space = s_local;
        pl.viewCount = 2;
        pl.views = pv;
        layers[nl++] = (const XrCompositionLayerBaseHeader *)&pl;
    }
    if (quad == VRQUAD_MENU && !s_menuOn && s_headOk) {
        /* the pause menu / the results come: world-locked where the head looks now (heading only), at eye level */
        XrVector3f f = qRot(s_head.orientation, v3(0.0f, 0.0f, -1.0f));
        float a = atan2f(-f.x, -f.z);
        s_menuQ.x = 0.0f, s_menuQ.y = sinf(a * 0.5f), s_menuQ.z = 0.0f, s_menuQ.w = cosf(a * 0.5f);
        s_menuP = qRot(s_menuQ, v3(0.0f, 0.0f, -MENU_DIST));
        s_menuP.x += s_head.position.x, s_menuP.y += s_head.position.y, s_menuP.z += s_head.position.z;
    }
    s_menuOn = quad == VRQUAD_MENU;
    if (s_fs.shouldRender && quad != VRQUAD_NONE && s_quad.sc) {
        /* HUD / menu: the whole (tall) image with its band; the virtual screen: the screen's part */
        int eh = quad == VRQUAD_SCREEN ? s_deskH : s_quad.h;
        float aspect = s_quad.w > 0 ? (float)eh / (float)s_quad.w : 0.5625f, shift;
        memset(&ql, 0, sizeof(ql));
        ql.type = XR_TYPE_COMPOSITION_LAYER_QUAD;
        ql.layerFlags = XR_COMPOSITION_LAYER_BLEND_TEXTURE_SOURCE_ALPHA_BIT;    /* premultiplied */
        ql.eyeVisibility = XR_EYE_VISIBILITY_BOTH;
        ql.subImage.swapchain = s_quad.sc;
        ql.subImage.imageRect.extent.width = s_quad.w;
        ql.subImage.imageRect.extent.height = eh;
        ql.pose.orientation.w = 1.0f;
        if (quad == VRQUAD_HUD && g_modern.vrHud == VRHUD_CAR && carPanel(&ql.pose)) {
            ql.space = s_local;
            ql.size.width = CARHUD_WIDTH;
        } else if (quad == VRQUAD_HUD) {    /* head-locked */
            ql.space = s_viewSp;
            {   /* the width: HUD_SHARE of the horizontal field of view the two eyes span */
                float a = (s_views[1].fov.angleRight - s_views[0].fov.angleLeft) * HUD_SHARE;
                if (a < HUD_MIN_DEG * 0.017453292f)
                    a = HUD_MIN_DEG * 0.017453292f;
                if (a > HUD_MAX_DEG * 0.017453292f)
                    a = HUD_MAX_DEG * 0.017453292f;
                ql.pose.position = v3(0.0f, 0.0f, -HUD_DIST);
                ql.size.width = 2.0f * HUD_DIST * tanf(a * 0.5f);
            }
        } else if (quad == VRQUAD_MENU) {   /* world-locked where the head looked when it came */
            ql.space = s_local;
            ql.pose.orientation = s_menuQ;
            ql.pose.position = s_menuP;
            ql.size.width = 2.0f * MENU_DIST * tanf(MENU_DEG * 0.5f * 0.017453292f);
        } else if (s_baseOk) {              /* the virtual screen in front of the seat */
            ql.space = s_local;
            ql.pose.orientation = s_baseQ;
            ql.pose.position = qRot(s_baseQ, v3(0.0f, 0.0f, -SCREEN_DIST));
            ql.pose.position.x += s_baseP.x;
            ql.pose.position.y += s_baseP.y;
            ql.pose.position.z += s_baseP.z;
            ql.size.width = SCREEN_WIDTH;
        } else {
            ql.space = s_viewSp;
            ql.pose.position = v3(0.0f, 0.0f, -SCREEN_DIST);
            ql.size.width = SCREEN_WIDTH;
        }
        ql.size.height = ql.size.width * aspect;
        /* the band under the screen: the quad lowered so that the screen's part keeps its centre (along the quad's
         * own up axis) */
        shift = s_quad.w > 0 && quad != VRQUAD_SCREEN ? ql.size.width * (float)(eh - s_deskH) / (2.0f * (float)s_quad.w)
                                                     : 0.0f;
        if (shift > 0.0f) {
            XrVector3f up = qRot(ql.pose.orientation, v3(0.0f, 1.0f, 0.0f));
            ql.pose.position.x -= up.x * shift;
            ql.pose.position.y -= up.y * shift;
            ql.pose.position.z -= up.z * shift;
        }
        layers[nl++] = (const XrCompositionLayerBaseHeader *)&ql;
    }
    memset(&ei, 0, sizeof(ei));
    ei.type = XR_TYPE_FRAME_END_INFO;
    ei.displayTime = s_fs.predictedDisplayTime;
    ei.environmentBlendMode = s_blend;
    ei.layerCount = (uint32_t)nl;
    ei.layers = nl ? layers : NULL;
    r = xrEndFrame(s_sess, &ei);
    if (XR_FAILED(r)) {
        static int logged;
        if (logged++ < 5)
            logMsg("vr: xrEndFrame failed (%s)", xrStr(r));
        if (r == XR_ERROR_SESSION_LOST || r == XR_ERROR_INSTANCE_LOST)
            lost("xrEndFrame: the session is lost");
    }
}

/* ---- the test aid RCCARSRE_VRFAKE: a simulated headset without a runtime ---- */

static void fakeTerm(void)
{
    int k;
    for (k = 0; k < 3; k++)
        if (s_fakeTex[k]) {
            ID3D11Texture2D_Release(s_fakeTex[k]);
            s_fakeTex[k] = NULL;
        }
    memset(&s_eye, 0, sizeof(s_eye));
    memset(&s_quad, 0, sizeof(s_quad));
    s_fake = 0;
    s_frameOn = s_stereoOk = 0;
    logMsg("vr: test aid released");
}

static int fakeSession(struct ID3D11Device *dev, int deskW, int deskH)
{
    D3D11_TEXTURE2D_DESC td;
    SWAP *sw[3];
    int k;
    QueryPerformanceFrequency(&s_qpcFreq);
    sw[0] = &s_eye[0], sw[1] = &s_eye[1], sw[2] = &s_quad;
    for (k = 0; k < 3; k++) {
        memset(sw[k], 0, sizeof(SWAP));
        memset(&td, 0, sizeof(td));
        td.Width = (UINT)(k < 2 ? 1248 * g_modern.vrFov / 100 : deskW);
        td.Height = (UINT)(k < 2 ? 1344 * g_modern.vrFov / 100 : VR_HUD_H(deskH));
        td.MipLevels = 1;
        td.ArraySize = 1;
        td.Format = DXGI_FORMAT_B8G8R8A8_TYPELESS;     /* as a runtime's sRGB swapchain's images */
        td.SampleDesc.Count = 1;
        td.Usage = D3D11_USAGE_DEFAULT;
        td.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        if (FAILED(ID3D11Device_CreateTexture2D((ID3D11Device *)dev, &td, NULL, &s_fakeTex[k]))) {
            logMsg("vr: test aid: no texture");
            fakeTerm();
            return 0;
        }
        sw[k]->img[0].texture = s_fakeTex[k];
        sw[k]->n = 1;
        sw[k]->w = (int)td.Width;
        sw[k]->h = (int)td.Height;
    }
    s_deskW = deskW;
    s_deskH = deskH;
    s_baseOk = 0;
    logMsg("vr: test aid session: eyes %i x %i, quad %i x %i, VrHud=%s", s_eye[0].w, s_eye[0].h, deskW, deskH,
           g_modern.vrHud == VRHUD_CAR ? "car" : "camera");
    return 1;
}

static float envDeg(const char *name)
{
    char v[32];
    return GetEnvironmentVariableA(name, v, sizeof(v)) ? (float)atof(v) * 0.017453292f : 0.0f;
}

static void fakeFrame(void)
{
    static LARGE_INTEGER last;
    static const float fovDeg[2][4] = {{-52.0f, 44.0f, 48.0f, -56.0f}, {-44.0f, 52.0f, 48.0f, -56.0f}};
    LARGE_INTEGER now;
    XrQuaternionf qy, qp;
    float yaw = envDeg("RCCARSRE_VRFAKE_YAW"), pitch = envDeg("RCCARSRE_VRFAKE_PITCH"), p;
    int k;
    QueryPerformanceCounter(&now);
    s_step = last.QuadPart ? (double)(now.QuadPart - last.QuadPart) / (double)s_qpcFreq.QuadPart : 1.0 / 72.0;
    last = now;
    memset(&s_fs, 0, sizeof(s_fs));
    s_fs.type = XR_TYPE_FRAME_STATE;
    s_fs.shouldRender = XR_TRUE;
    s_fs.predictedDisplayPeriod = 13888889;
    s_frameOn = 1;
    s_gOk = 0;
    s_carOk = 0;
    if (!s_baseOk) {                /* the centre: straight ahead at the origin */
        memset(&s_head, 0, sizeof(s_head));
        s_head.orientation.w = 1.0f;
        s_headOk = 1;
        recentre();
    }
    /* the head turned right by yaw (about -y in XR) and up by pitch (about +x) */
    qy.x = 0.0f, qy.y = sinf(-yaw * 0.5f), qy.z = 0.0f, qy.w = cosf(-yaw * 0.5f);
    qp.x = sinf(pitch * 0.5f), qp.y = 0.0f, qp.z = 0.0f, qp.w = cosf(pitch * 0.5f);
    s_head.orientation = qMul(qy, qp);
    s_head.position = v3(0.0f, 0.0f, 0.0f);
    if (s_recentreReq)
        recentre();
    p = (float)g_modern.vrFov / 100.0f;
    for (k = 0; k < 2; k++) {
        XrVector3f off = qRot(s_head.orientation, v3(k ? 0.032f : -0.032f, 0.0f, 0.0f));
        memset(&s_views[k], 0, sizeof(s_views[k]));
        s_views[k].type = XR_TYPE_VIEW;
        s_views[k].pose.orientation = s_head.orientation;
        s_views[k].pose.position = off;
        s_views[k].fov.angleLeft = fovDeg[k][0] * 0.017453292f;
        s_views[k].fov.angleRight = fovDeg[k][1] * 0.017453292f;
        s_views[k].fov.angleUp = fovDeg[k][2] * 0.017453292f;
        s_views[k].fov.angleDown = fovDeg[k][3] * 0.017453292f;
        s_fov[k].angleLeft = atanf(tanf(s_views[k].fov.angleLeft) * p);
        s_fov[k].angleRight = atanf(tanf(s_views[k].fov.angleRight) * p);
        s_fov[k].angleUp = atanf(tanf(s_views[k].fov.angleUp) * p);
        s_fov[k].angleDown = atanf(tanf(s_views[k].fov.angleDown) * p);
    }
    s_stereoOk = 1;
}
