/* The Win32 output of the rebuild's own mixer (new code, not in the original; 2026-12-29; include\sndmix.h): the
 * default playback device through WASAPI, shared mode, event driven, 48 kHz stereo float (Windows converts to the
 * device's own format). The mix runs in this file's thread alone, never in the game's; the other calls of the mixer
 * take the same critical section, held for one block (256 frames, a small part of a millisecond) at a time.
 * Latency: the shared buffer Windows gives (22 ms at a 10 ms period, asked for 20 ms), less than DirectSound's.
 * The device: when it goes away, or another one becomes the default (looked at once a second), the stream is opened
 * anew; without any device the voices still move on in real time, so nothing piles up. A minimised window changes
 * nothing here (the thread is its own); BackgroundSound mutes through the primary volume, as with DirectSound.
 * The volume: the process session's (ISimpleAudioVolume), which is what DirectSound's primary volume is. */
#if defined(_WIN32) && !defined(RCRE_PLAT_SDL)      /* (the SDL build has dsmix.h and SDL audio) */
#define COBJMACROS
#include <windows.h>
#include <mmreg.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <audiopolicy.h>
#include <string.h>
#include "gm.h"
#include "modern.h"
#include "sndmix.h"

void __cdecl logMsg(const char *fmt, ...);

static const GUID s_clsidEnum = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static const GUID s_iidEnum = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static const GUID s_iidClient = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}};
static const GUID s_iidRender = {0xf294acfc, 0x3146, 0x4483, {0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2}};
static const GUID s_iidVolume = {0x87ce5498, 0x68d6, 0x44e5, {0x92, 0x15, 0x6d, 0xa4, 0x7e, 0xf8, 0x83, 0xd8}};

#define OUT_RATE 48000
#define OUT_BLOCK 256

static CRITICAL_SECTION s_cs;
static HANDLE s_thread, s_ready;
static volatile LONG s_quit;
static volatile LONG s_volBits = 0x3f800000;    /* the session's volume asked for (a float) */

typedef struct OUTDEV {
    IMMDeviceEnumerator *en;
    IAudioClient *ac;
    IAudioRenderClient *rc;
    ISimpleAudioVolume *vol;
    HANDLE ev;
    UINT32 frames;
    WCHAR id[256];
    LONG volSet;
} OUTDEV;

static void lock(void)
{
    EnterCriticalSection(&s_cs);
}

static void unlock(void)
{
    LeaveCriticalSection(&s_cs);
}

static double seconds(void)
{
    static LARGE_INTEGER f;
    LARGE_INTEGER t;
    if (!f.QuadPart)
        QueryPerformanceFrequency(&f);
    QueryPerformanceCounter(&t);
    return (double)t.QuadPart / (double)f.QuadPart;
}

static IMMDevice *defaultDevice(OUTDEV *o, WCHAR *id, int n)
{
    IMMDevice *d = NULL;
    LPWSTR s = NULL;
    id[0] = 0;
    if (!o->en || FAILED(IMMDeviceEnumerator_GetDefaultAudioEndpoint(o->en, eRender, eConsole, &d)))
        return NULL;
    if (SUCCEEDED(IMMDevice_GetId(d, &s)) && s) {
        lstrcpynW(id, s, n);
        CoTaskMemFree(s);
    }
    return d;
}

static void closeDevice(OUTDEV *o)
{
    if (o->ac)
        IAudioClient_Stop(o->ac);
    if (o->vol)
        ISimpleAudioVolume_Release(o->vol);
    if (o->rc)
        IAudioRenderClient_Release(o->rc);
    if (o->ac)
        IAudioClient_Release(o->ac);
    o->vol = NULL;
    o->rc = NULL;
    o->ac = NULL;
}

static int openDevice(OUTDEV *o)
{
    WAVEFORMATEX wf;
    IMMDevice *d = defaultDevice(o, o->id, 256);
    HRESULT hr;
    BYTE *p;
    if (!d)
        return 0;
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_IEEE_FLOAT;
    wf.nChannels = 2;
    wf.nSamplesPerSec = OUT_RATE;
    wf.wBitsPerSample = 32;
    wf.nBlockAlign = 8;
    wf.nAvgBytesPerSec = OUT_RATE * 8;
    hr = IMMDevice_Activate(d, &s_iidClient, CLSCTX_ALL, NULL, (void **)&o->ac);
    IMMDevice_Release(d);
    if (SUCCEEDED(hr))
        hr = IAudioClient_Initialize(o->ac, AUDCLNT_SHAREMODE_SHARED,
                                     AUDCLNT_STREAMFLAGS_EVENTCALLBACK | AUDCLNT_STREAMFLAGS_AUTOCONVERTPCM |
                                         AUDCLNT_STREAMFLAGS_SRC_DEFAULT_QUALITY, 200000, 0, &wf, NULL);
    if (SUCCEEDED(hr))
        hr = IAudioClient_SetEventHandle(o->ac, o->ev);
    if (SUCCEEDED(hr))
        hr = IAudioClient_GetBufferSize(o->ac, &o->frames);
    if (SUCCEEDED(hr))
        hr = IAudioClient_GetService(o->ac, &s_iidRender, (void **)&o->rc);
    if (SUCCEEDED(hr) && FAILED(IAudioClient_GetService(o->ac, &s_iidVolume, (void **)&o->vol)))
        o->vol = NULL;
    if (SUCCEEDED(hr)) {            /* (the session's volume first: the first sample is at the right level) */
        o->volSet = s_volBits;
        if (o->vol)
            ISimpleAudioVolume_SetMasterVolume(o->vol, *(float *)&o->volSet, NULL);
        if (SUCCEEDED(IAudioRenderClient_GetBuffer(o->rc, o->frames, &p)))
            IAudioRenderClient_ReleaseBuffer(o->rc, o->frames, AUDCLNT_BUFFERFLAGS_SILENT);
        hr = IAudioClient_Start(o->ac);
    }
    if (FAILED(hr)) {
        closeDevice(o);
        return 0;
    }
    logMsg("sndout: the own mixer plays through WASAPI, 48 kHz stereo, a buffer of %u frames (%.1f ms)", o->frames,
           (double)o->frames * 1000.0 / OUT_RATE);
    return 1;
}

static void mixTo(float *out, UINT32 n)
{
    while (n > 0) {
        UINT32 c = n > OUT_BLOCK ? OUT_BLOCK : n;
        lock();
        smMix(out, (int)c);
        unlock();
        out += 2 * c;
        n -= c;
    }
}

/* the log at the end: passes, those that found the buffer empty (a gap), the time of the mixing */
static unsigned s_passes, s_dry;
static double s_cost, s_worst;

static DWORD WINAPI outThread(LPVOID arg)
{
    OUTDEV o;
    static float dump[2 * OUT_BLOCK];
    double last, look, retry = 0.0, now;
    HANDLE task = NULL;
    DWORD idx = 0;
    HMODULE avrt = LoadLibraryA("avrt.dll");
    int bad = 0;
    (void)arg;
    memset(&o, 0, sizeof(o));
    CoInitializeEx(NULL, COINIT_MULTITHREADED);
    CoCreateInstance(&s_clsidEnum, NULL, CLSCTX_ALL, &s_iidEnum, (void **)&o.en);
    o.ev = CreateEventA(NULL, FALSE, FALSE, NULL);
    if (avrt) {
        HANDLE(WINAPI * set)(LPCSTR, LPDWORD) = (HANDLE(WINAPI *)(LPCSTR, LPDWORD))GetProcAddress(avrt, "AvSetMmThreadCharacteristicsA");
        if (set)
            task = set("Pro Audio", &idx);
    }
    if (!task)
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_TIME_CRITICAL);
    if (!openDevice(&o))
        logMsg("sndout: no playback device now; it is looked for every half second");
    SetEvent(s_ready);
    last = look = seconds();
    while (!s_quit) {
        if (!o.ac) {                /* no device: the voices' time goes on */
            Sleep(10);
            now = seconds();
            while (now - last >= (double)OUT_BLOCK / OUT_RATE) {
                if (now - last > 0.5)
                    last = now - 0.1;
                mixTo(dump, OUT_BLOCK);
                last += (double)OUT_BLOCK / OUT_RATE;
            }
            if (now - retry > 0.5) {
                retry = now;
                if (openDevice(&o))
                    look = now;
            }
            continue;
        }
        bad = WaitForSingleObject(o.ev, 500) != WAIT_OBJECT_0;
        now = last = seconds();
        if (!bad) {
            UINT32 pad = 0, n;
            BYTE *p;
            if (FAILED(IAudioClient_GetCurrentPadding(o.ac, &pad)))
                bad = 1;
            else if ((n = o.frames - pad) > 0) {
                if (FAILED(IAudioRenderClient_GetBuffer(o.rc, n, &p)))
                    bad = 1;
                else {
                    double t0 = seconds();
                    mixTo((float *)p, n);
                    if (g_modern.mute)          /* (-mute: the device gets exact zeros, whatever the mix does) */
                        memset(p, 0, (size_t)n * 8);
                    s_passes++;
                    s_dry += pad == 0;
                    t0 = seconds() - t0;
                    s_cost += t0;
                    s_worst = t0 > s_worst ? t0 : s_worst;
                    bad = FAILED(IAudioRenderClient_ReleaseBuffer(o.rc, n, 0));
                }
            }
        }
        if (o.vol && s_volBits != o.volSet) {
            o.volSet = s_volBits;
            ISimpleAudioVolume_SetMasterVolume(o.vol, *(float *)&o.volSet, NULL);
        }
        if (!bad && now - look > 1.0) {     /* another default device? */
            WCHAR id[256];
            IMMDevice *d = defaultDevice(&o, id, 256);
            look = now;
            if (d)
                IMMDevice_Release(d);
            bad = d && id[0] && lstrcmpW(id, o.id);
        }
        if (bad) {
            logMsg("sndout: the playback device went away or another one is the default now: opened anew");
            closeDevice(&o);
            retry = 0.0;
        }
    }
    if (o.vol) {                    /* (Windows remembers the volume for the exe: the last one asked for stays) */
        o.volSet = s_volBits;
        ISimpleAudioVolume_SetMasterVolume(o.vol, *(float *)&o.volSet, NULL);
    }
    if (s_passes)
        logMsg("sndout: %u passes, %u found the buffer empty, mixing %.0f us on average, %.0f us at worst", s_passes, s_dry,
               s_cost / s_passes * 1e6, s_worst * 1e6);
    closeDevice(&o);
    if (o.en)
        IMMDeviceEnumerator_Release(o.en);
    CloseHandle(o.ev);
    CoUninitialize();
    return 0;
}

int sndOutOpen(void)
{
    if (s_thread)
        return 1;
    InitializeCriticalSection(&s_cs);
    smSetLock(lock, unlock);
    s_quit = 0;
    s_ready = CreateEventA(NULL, TRUE, FALSE, NULL);
    s_thread = CreateThread(NULL, 0, outThread, NULL, 0, NULL);
    if (!s_thread)
        return 0;
    WaitForSingleObject(s_ready, 3000);
    return 1;
}

int sndOutVolume(float gain)
{
    float g = gain < 0.0f ? 0.0f : gain > 1.0f ? 1.0f : gain;
    InterlockedExchange(&s_volBits, *(LONG *)&g);
    return 1;
}

void sndOutClose(void)
{
    if (!s_thread)
        return;
    InterlockedExchange(&s_quit, 1);
    WaitForSingleObject(s_thread, 3000);
    CloseHandle(s_thread);
    CloseHandle(s_ready);
    s_thread = s_ready = NULL;
    smSetLock(NULL, NULL);
    DeleteCriticalSection(&s_cs);
}
#else
typedef int sndWin32Only;           /* (no empty unit) */
#endif
