/* The default playback device watched for the DirectSound path (new code, not in the original; 2027-01-02, GitHub issue 2:
 * the game lost every sound but the music). The original's driver is made once, on the device that is the default at the
 * start; when that device goes away (a headset, a screen's speakers, a driver that starts anew) its buffers stay silent for good,
 * while the music opens its own for every track. snd.c makes the driver again when this says so. Windows calls the notification
 * on a thread of its own: only a number is set. */
#if defined(_WIN32) && !defined(RCRE_PLAT_SDL)
#define COBJMACROS
#include <windows.h>
#include <mmdeviceapi.h>
#include "sndwatch.h"

static const GUID s_clsidEnum = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static const GUID s_iidEnum = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static const GUID s_iidClient = {0x7991eec9, 0x7e89, 0x4d85, {0x83, 0x90, 0x6c, 0x70, 0x3c, 0xec, 0x60, 0xc0}};
static const GUID s_iidUnknown = {0x00000000, 0x0000, 0x0000, {0xc0, 0x00, 0x00, 0x00, 0x00, 0x00, 0x00, 0x46}};

static IMMDeviceEnumerator *s_en;
static volatile LONG s_changes;

static HRESULT STDMETHODCALLTYPE nQuery(IMMNotificationClient *t, REFIID iid, void **out)
{
    if (IsEqualGUID(iid, &s_iidClient) || IsEqualGUID(iid, &s_iidUnknown)) {
        *out = t;
        return S_OK;
    }
    *out = NULL;
    return E_NOINTERFACE;
}

/* (a static object: never freed) */
static ULONG STDMETHODCALLTYPE nRef(IMMNotificationClient *t) { (void)t; return 1; }
static HRESULT STDMETHODCALLTYPE nState(IMMNotificationClient *t, LPCWSTR id, DWORD st) { (void)t; (void)id; (void)st; return S_OK; }
static HRESULT STDMETHODCALLTYPE nAdded(IMMNotificationClient *t, LPCWSTR id) { (void)t; (void)id; return S_OK; }

static HRESULT STDMETHODCALLTYPE nDefault(IMMNotificationClient *t, EDataFlow flow, ERole role, LPCWSTR id)
{
    (void)t;
    if (flow == eRender && role == eConsole && id)      /* (no id: no device is left, nothing to open) */
        InterlockedIncrement(&s_changes);
    return S_OK;
}

static HRESULT STDMETHODCALLTYPE nProp(IMMNotificationClient *t, LPCWSTR id, const PROPERTYKEY key)
{
    (void)t; (void)id; (void)key;
    return S_OK;
}

static IMMNotificationClientVtbl s_vt = {nQuery, nRef, nRef, nState, nAdded, nAdded, nDefault, nProp};
static IMMNotificationClient s_client = {&s_vt};

void sndWatchStart(void)
{
    if (s_en)
        return;
    CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);     /* (already so or otherwise: no matter) */
    if (FAILED(CoCreateInstance(&s_clsidEnum, NULL, CLSCTX_ALL, &s_iidEnum, (void **)&s_en)))
        s_en = NULL;
    if (s_en && FAILED(IMMDeviceEnumerator_RegisterEndpointNotificationCallback(s_en, &s_client))) {
        IMMDeviceEnumerator_Release(s_en);
        s_en = NULL;
    }
}

void sndWatchStop(void)
{
    if (!s_en)
        return;
    IMMDeviceEnumerator_UnregisterEndpointNotificationCallback(s_en, &s_client);
    IMMDeviceEnumerator_Release(s_en);
    s_en = NULL;
}

int sndWatchChanges(void)
{
    return (int)s_changes;
}
#else
typedef int sndWatchWin32Only;      /* (no empty unit) */
#endif
