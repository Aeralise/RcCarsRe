/* [Controls] PadHaptics (not in the original, which knows no gamepad): what goes to a Sony pad beside its HID output
 * report - the DualSense's voice coils (left / right), fed with the signal padfx.c synthesises from the car's state and
 * its events. research\reimpl\pad_feedback.md has the whole design. Also the pads' speaker (PadSpeaker, USB only): the
 * sounds of what the player's own car hits, and rc.padSound (dropped by the user on 2026-11-15, back on 2026-12-29 as
 * a switch, for the hits).
 *
 * Over USB both pads are a Windows audio device of their own (the DualSense a 4-channel endpoint: channels 1 / 2 the
 * speaker / headset, 3 / 4 the voice coils - the layout chiaki-ng uses; the DualShock 4 a stereo headset endpoint). The
 * endpoint of a player's pad is the active render endpoint with the HID device's container id (the endpoint's device
 * node SWD\MMDEVAPI\<id>, DEVPKEY_Device_ContainerId through cfgmgr32), else - with a single Sony pad - the one whose
 * name has "DualSense" or "Wireless Controller". It gets a WASAPI shared-mode stream of its own (the mix format, 200 ms
 * buffer), apart from the game's DirectSound mixer.
 * Over Bluetooth the pads have no Windows audio device: the coils take HID reports (below); the speaker would need
 * Sony's own reports with encoded audio - not done (the user's choice).
 * The user's rule: only the pad's own endpoint is ever opened. Not found, lost, or failing to open: nothing is played
 * on the pad path (never the default output or any other device); it is looked for again when a pad connects (its HID
 * path changes or comes back). */
#define COBJMACROS
#include <windows.h>
#include <mmdeviceapi.h>
#include <audioclient.h>
#include <cfgmgr32.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "modern.h"
#include "snd.h"
#include "racers.h"
#include "racelogic.h"
#include "race.h"
#include "carphys.h"
#include "collreg.h"
#include "gamepad.h"
#include "padfx.h"
#include "r3dscene.h"

#pragma comment(lib, "cfgmgr32.lib")

static const GUID s_clsidEnum = {0xbcde0395, 0xe52f, 0x467c, {0x8e, 0x3d, 0xc4, 0x57, 0x92, 0x91, 0x69, 0x2e}};
static const GUID s_iidEnum = {0xa95664d2, 0x9614, 0x4f35, {0xa7, 0x46, 0xde, 0x8d, 0xb6, 0x36, 0x17, 0xe6}};
static const GUID s_iidClient = {0x1cb9ad4c, 0xdbfa, 0x4c32, {0xb1, 0x78, 0xc2, 0xf5, 0x68, 0xa7, 0x03, 0xb2}};
static const GUID s_iidRender = {0xf294acfc, 0x3146, 0x4483, {0xa7, 0xbf, 0xad, 0xdc, 0xa7, 0xc2, 0x60, 0xe2}};
static const GUID s_subFloat = {0x00000003, 0x0000, 0x0010, {0x80, 0x00, 0x00, 0xaa, 0x00, 0x38, 0x9b, 0x71}};
static const DEVPROPKEY s_keyContainer = {{0x8c7ed206, 0x3f8a, 0x4827, {0xb3, 0xab, 0xae, 0x9e, 0x1f, 0xae, 0xfc, 0x6c}}, 2};
static const DEVPROPKEY s_keyInstance = {{0x78c34fc8, 0x104a, 0x4aca, {0x9e, 0xa4, 0x52, 0x4d, 0x52, 0x99, 0x6e, 0x57}}, 256};
static const PROPERTYKEY s_keyName = {{0xa45c254e, 0xdf1c, 0x4efd, {0x80, 0x20, 0x67, 0xd1, 0x46, 0xa8, 0x50, 0xe0}}, 14};

#define CACHE 64
#define SPK_SINK_RATE 48000         /* the test sink's speaker.wav */

#define HAPT_RATE PFX_RATE          /* the haptics' sample rate, 3000 Hz (SAxense) */

typedef struct PCM {                /* a sound as mono float at its own rate */
    char name[200];
    float *s;
    int n;
    int rate;
    float *h;                       /* (PadHaptics) the same at 3000 Hz, made at the first use */
    int hn;
} PCM;

typedef struct SPK {                /* a pad's endpoint (its worker thread's) */
    int ok;
    IAudioClient *ac;
    IAudioRenderClient *rc;
    UINT32 bufFrames;
    int rate, channels, isFloat, bits;
    char name[128];
} SPK;

static PCM s_cache[CACHE];
static int s_nCache;
static volatile LONG s_listed;      /* the render endpoints logged once */

/* the container id of a device node by its instance id (wide) */
static int containerOfInstance(const WCHAR *inst, GUID *out)
{
    DEVINST dn;
    DEVPROPTYPE type;
    ULONG size = sizeof(GUID);
    if (CM_Locate_DevNodeW(&dn, (DEVINSTID_W)inst, CM_LOCATE_DEVNODE_NORMAL) != CR_SUCCESS)
        return 0;
    return CM_Get_DevNode_PropertyW(dn, &s_keyContainer, &type, (PBYTE)out, &size, 0) == CR_SUCCESS &&
           type == DEVPROP_TYPE_GUID;
}

static int containerOfHid(const char *path, GUID *out)
{
    WCHAR wpath[512], inst[512];
    DEVPROPTYPE type;
    ULONG size = sizeof(inst);
    MultiByteToWideChar(CP_ACP, 0, path, -1, wpath, 512);
    if (CM_Get_Device_Interface_PropertyW(wpath, &s_keyInstance, &type, (PBYTE)inst, &size, 0) != CR_SUCCESS)
        return 0;
    return containerOfInstance(inst, out);
}

static void guidText(const GUID *g, char *out, int size)
{
    _snprintf(out, size, "{%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x}", g->Data1, g->Data2, g->Data3,
              g->Data4[0], g->Data4[1], g->Data4[2], g->Data4[3], g->Data4[4], g->Data4[5], g->Data4[6], g->Data4[7]);
    out[size - 1] = 0;
}

static void spkClose(SPK *k)
{
    if (k->ac)
        IAudioClient_Stop(k->ac);
    if (k->rc)
        IAudioRenderClient_Release(k->rc);
    if (k->ac)
        IAudioClient_Release(k->ac);
    k->ac = NULL;
    k->rc = NULL;
    k->ok = 0;
}

/* the stream on the endpoint */
static int spkOpen(SPK *k, IMMDevice *dev)
{
    WAVEFORMATEX *wf = NULL;
    HRESULT hr = IMMDevice_Activate(dev, &s_iidClient, CLSCTX_ALL, NULL, (void **)&k->ac);
    if (FAILED(hr) || FAILED(IAudioClient_GetMixFormat(k->ac, &wf)) || !wf)
        goto fail;
    k->rate = (int)wf->nSamplesPerSec;
    k->channels = wf->nChannels;
    k->bits = wf->wBitsPerSample;
    k->isFloat = wf->wFormatTag == WAVE_FORMAT_IEEE_FLOAT ||
                 (wf->wFormatTag == WAVE_FORMAT_EXTENSIBLE && wf->cbSize >= 22 &&
                  !memcmp(&((WAVEFORMATEXTENSIBLE *)wf)->SubFormat, &s_subFloat, sizeof(GUID)));
    if (!(k->isFloat && k->bits == 32) && !(!k->isFloat && k->bits == 16))
        goto fail;
    hr = IAudioClient_Initialize(k->ac, AUDCLNT_SHAREMODE_SHARED, 0, 2000000, 0, wf, NULL);
    if (FAILED(hr) || FAILED(IAudioClient_GetBufferSize(k->ac, &k->bufFrames)) ||
        FAILED(IAudioClient_GetService(k->ac, &s_iidRender, (void **)&k->rc)) || FAILED(IAudioClient_Start(k->ac)))
        goto fail;
    CoTaskMemFree(wf);
    k->ok = 1;
    return 1;
fail:
    if (wf)
        CoTaskMemFree(wf);
    logWarn("PADSPK: the pad's audio endpoint %s can't be opened (0x%08lx)", k->name, (unsigned long)hr);
    spkClose(k);
    return 0;
}

/* a RIFF WAVE PCM (8 / 16 bit) into mono float */
static int decode(const unsigned char *d, unsigned size, PCM *out)
{
    const unsigned char *p, *fmt = NULL, *pcm = NULL;
    unsigned len, pcmLen = 0;
    int ch, bits, n, i, c;
    if (!d || size < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4))
        return 0;
    for (p = d + 12; p + 8 <= d + size; p += 8 + ((len + 1) & ~1u)) {
        len = (unsigned)p[4] | (unsigned)p[5] << 8 | (unsigned)p[6] << 16 | (unsigned)p[7] << 24;
        if (p + 8 + len > d + size)
            len = (unsigned)(d + size - p - 8);
        if (!memcmp(p, "fmt ", 4) && len >= 16)
            fmt = p + 8;
        else if (!memcmp(p, "data", 4))
            pcm = p + 8, pcmLen = len;
    }
    if (!fmt || !pcm || (fmt[0] | fmt[1] << 8) != 1)
        return 0;
    ch = fmt[2] | fmt[3] << 8;
    out->rate = (int)((unsigned)fmt[4] | (unsigned)fmt[5] << 8 | (unsigned)fmt[6] << 16 | (unsigned)fmt[7] << 24);
    bits = fmt[14] | fmt[15] << 8;
    if (ch < 1 || (bits != 8 && bits != 16) || out->rate < 1000)
        return 0;
    n = (int)(pcmLen / (unsigned)(ch * bits / 8));
    if (n <= 0 || !(out->s = (float *)memAlloc((size_t)n * sizeof(float))))
        return 0;
    for (i = 0; i < n; i++) {
        float a = 0.0f;
        for (c = 0; c < ch; c++) {
            const unsigned char *q = pcm + ((size_t)i * ch + c) * (bits / 8);
            a += bits == 8 ? ((float)q[0] - 128.0f) / 128.0f : (float)(short)(q[0] | q[1] << 8) / 32768.0f;
        }
        out->s[i] = a / (float)ch;
    }
    out->n = n;
    return 1;
}

static const PCM *pcmOf(const char *name, const unsigned char *wave, unsigned size)
{
    PCM *e;
    unsigned char *d = NULL;
    int i, ok;
    for (i = 0; name && i < s_nCache; i++)
        if (!_stricmp(s_cache[i].name, name))
            return s_cache[i].s ? &s_cache[i] : NULL;
    if (s_nCache >= CACHE)
        return NULL;
    e = &s_cache[s_nCache++];
    memset(e, 0, sizeof(*e));
    lstrcpynA(e->name, name ? name : "", sizeof(e->name));
    if (!wave)
        wave = d = sndGameSoundFile(name, &size);
    ok = decode(wave, size, e);
    memFree(d);
    if (!ok)
        logWarn("PADSPK: the sound %s can't be read (a RIFF WAVE PCM is needed)", e->name);
    return ok ? e : NULL;
}

/* the haptics' version of a sound: 3000 Hz, each output sample the mean of the source samples of its 1/3000 s (a box
 * filter: the anti-aliasing of the down-sampling), clamped */
static int hapticsOf(PCM *p)
{
    int i, n;
    double step;
    if (p->h)
        return 1;
    step = (double)p->rate / HAPT_RATE;
    n = (int)(p->n / step);
    if (n <= 0 || !(p->h = (float *)memAlloc((size_t)n * sizeof(float))))
        return 0;
    for (i = 0; i < n; i++) {
        int a = (int)(i * step), b = (int)((i + 1) * step), j;
        float s = 0.0f;
        if (b <= a)
            b = a + 1;
        if (b > p->n)
            b = p->n;
        for (j = a; j < b; j++)
            s += p->s[j];
        s = b > a ? s / (float)(b - a) : 0.0f;
        p->h[i] = s > 1.0f ? 1.0f : s < -1.0f ? -1.0f : s;
    }
    p->hn = n;
    return 1;
}

/* ---- the players' outputs ----
 * One output per player (HAPTOUT): his synthesiser (padfx.c PADFX) and a worker thread of its own that renders and sends,
 * so the game's thread never waits for a device; the two share the state under a lock held for a copy only.
 *  - Bluetooth: report 0x32 (padhid.c padHidHapticsReport; the protocol after SAxense by egormanga / Sdore,
 *    https://apps.sdore.me/SAxense) every 10.67 ms with 32 frames of s8 stereo at 3000 Hz, through the thread's own
 *    handle to the pad's HID path. Four reports of silence end a sound, then nothing is sent until the next one.
 *  - USB: the DualSense's 4-channel audio endpoint, channels 3 / 4 the left / right coil (the layout chiaki-ng uses;
 *    1 / 2 the speaker), about 25 ms ahead, the 3000 Hz raised to the endpoint's rate by a cubic interpolation.
 *  - No coils (a DualShock 4, an Xbox pad) or no way to them (the endpoint missing): padHapticsLive is 0 and gamepad.c
 *    uses the motors.
 *  - The test sink (gamepad.c RCCARSRE_PADSINK): a WAV file, made by the game's clock on the game's thread, or with
 *    `live` by the worker at the Bluetooth pace.
 * PadHaptics=0, Rumble=0, the game in the background, the race paused: faded out within about 45 ms (padfx.c). The
 * exit, the crash filter: cut at once. A game thread that stands still (a level being loaded, a hang) for 300 ms: the
 * worker fades out by itself. */

typedef struct HAPTOUT {
    char path[512];                 /* the pad it runs for ("": none) */
    int player, kind, bt, sink, other;
    HANDLE thread, wake;
    volatile LONG stop;
    volatile LONG live;             /* 1 the device takes the haptics, -1 it can't (not tried again for this pad) */
    SPK spk;                        /* (USB, the thread's) */
    PSPKMIX mix;                    /* the speaker's sounds (PadSpeaker; under the lock) */
    volatile LONG spkOk;            /* (USB) the endpoint takes them */
    float hist[2][4];               /* (USB) the last 3000 Hz samples, for the interpolation */
    double frac;
    float blk[2 * 16];
    int blkPos;
    unsigned sent, sentSound;       /* reports written: in all, of the current sound */
    double sq[2], worst;            /* the last second's log (outStat): the squares sent, the longest write in ms */
    float top;
    unsigned nFr, nRep;
    DWORD statT;
    int logged;
} HAPTOUT;

static HAPTOUT *s_out[2];
static PADFX s_fx[2];
static CRITICAL_SECTION s_cs[2];
static int s_csMade;
static int s_closed;                /* the pads were handed back (padResetAll): nothing sounds any more */
static int s_allowed;               /* hapticsAllowed at the last frame (the game's thread) */
static volatile LONG s_beat;        /* GetTickCount at the last padSpeakerFrame */
static PFXCAR s_car[2];
static char s_noCoils[2][512];      /* "no coils" logged for this pad */
static struct {                     /* the test sink's files */
    FILE *wav, *ev, *car;
    FILE *spk, *hit;                /* (PadSpeaker) speaker.wav, hits.csv */
    long long frames, spkFrames;
    int opened;
} s_sink;

static void fxMake(void)
{
    int i;
    if (s_csMade)
        return;
    s_csMade = 1;
    for (i = 0; i < 2; i++) {
        InitializeCriticalSection(&s_cs[i]);
        pfxInit(&s_fx[i], 0x2545f491u + (unsigned)i * 77u);
    }
}

static signed char toS8(float s)
{
    s = s > 1.0f ? 1.0f : s < -1.0f ? -1.0f : s;
    return (signed char)(int)floorf(s * 127.0f + 0.5f);
}

/* the next n frames of a player's haptics; *send 0 when there is nothing to send, *deep after a second of silence */
static void fxTake(int p, float *out, int n, int *send, int *deep)
{
    EnterCriticalSection(&s_cs[p]);
    if (GetTickCount() - (DWORD)s_beat > 300)
        pfxStop(&s_fx[p]);
    pfxRender(&s_fx[p], out, n);
    *send = pfxStreaming(&s_fx[p]);
    *deep = s_fx[p].quiet >= PFX_RATE && !*send;
    LeaveCriticalSection(&s_cs[p]);
}

/* ---- the test sink's files ---- */

static void put32(FILE *f, unsigned v)
{
    unsigned char b[4] = {(unsigned char)v, (unsigned char)(v >> 8), (unsigned char)(v >> 16), (unsigned char)(v >> 24)};
    fwrite(b, 1, 4, f);
}

static void sinkWave(FILE *f, unsigned channels, unsigned rate, long long frames)
{
    long at;
    if (!f)
        return;
    at = ftell(f);
    fseek(f, 0, SEEK_SET);
    fwrite("RIFF", 1, 4, f), put32(f, (unsigned)(36 + frames * 2 * channels));
    fwrite("WAVEfmt ", 1, 8, f), put32(f, 16), put32(f, 1 | channels << 16);
    put32(f, rate), put32(f, rate * 2 * channels), put32(f, 2 * channels | 16 << 16);
    fwrite("data", 1, 4, f), put32(f, (unsigned)(frames * 2 * channels));
    if (at > 44)
        fseek(f, at, SEEK_SET);
    fflush(f);
}

static void sinkHeader(void)
{
    sinkWave(s_sink.wav, 2, HAPT_RATE, s_sink.frames);
    sinkWave(s_sink.spk, 1, SPK_SINK_RATE, s_sink.spkFrames);
}

static FILE *sinkFile(const char *name, const char *mode)
{
    char p[MAX_PATH];
    _snprintf(p, sizeof(p), "%s\\%s", padSinkDir(), name);
    p[sizeof(p) - 1] = 0;
    return fopen(p, mode);
}

static void sinkOpen(void)
{
    if (s_sink.opened)
        return;
    s_sink.opened = 1;
    s_sink.wav = sinkFile("haptics.wav", "wb");
    s_sink.ev = sinkFile("events.csv", "w");
    s_sink.car = sinkFile("car.csv", "w");
    if (g_modern.padSpeaker) {
        s_sink.spk = sinkFile("speaker.wav", "wb");
        s_sink.hit = sinkFile("hits.csv", "w");
        if (s_sink.hit)
            fprintf(s_sink.hit, "t,player,channel,sound,strength,gain,pitch,result\n");
    }
    sinkHeader();
    if (s_sink.ev)
        fprintf(s_sink.ev, "t,wavframe,player,event,strength,side,front,felt\n");
    if (s_sink.car)
        fprintf(s_sink.car, "t,player,run,speed,surfL,surfR,contL,contR,spinL,spinR,lockL,lockR,driftL,driftR,water,revs,"
                "throttle,engine,boost,rain,wind,frontVL,frontVR,lvlL,lvlR,hzL,hzR,rearOnly,stream\n");
}

static void sinkFrames(const float *b, int n, int s8)
{
    int i;
    if (!s_sink.wav)
        return;
    for (i = 0; i < 2 * n; i++) {
        short v = s8 ? (short)(toS8(b[i]) * 258) : (short)(b[i] * 32767.0f);
        fwrite(&v, 2, 1, s_sink.wav);
    }
    s_sink.frames += n;
}

/* the speaker's sounds up to the game's clock */
static void sinkSpeaker(int p)
{
    long long want = (long long)(padSinkTime() * SPK_SINK_RATE) - s_sink.spkFrames;
    float b[256];
    while (s_sink.spk && want > 0) {
        int n = want > 256 ? 256 : (int)want, i;
        EnterCriticalSection(&s_cs[p]);
        pspkRender(&s_out[p]->mix, SPK_SINK_RATE, b, n);
        LeaveCriticalSection(&s_cs[p]);
        for (i = 0; i < n; i++) {
            short v = (short)(b[i] * 32767.0f);
            fwrite(&v, 2, 1, s_sink.spk);
        }
        s_sink.spkFrames += n;
        want -= n;
    }
}

/* the endpoint of the output's pad found and opened (on the worker thread) */
static int spkFind(HAPTOUT *o)
{
    SPK *k = &o->spk;
    IMMDeviceEnumerator *en = NULL;
    IMMDeviceCollection *col = NULL;
    UINT n = 0, i;
    GUID want;
    char gt[64];
    int haveC = containerOfHid(o->path, &want);
    gt[0] = 0;
    if (haveC)
        guidText(&want, gt, sizeof(gt));
    if (FAILED(CoCreateInstance(&s_clsidEnum, NULL, CLSCTX_ALL, &s_iidEnum, (void **)&en)) ||
        FAILED(IMMDeviceEnumerator_EnumAudioEndpoints(en, eRender, DEVICE_STATE_ACTIVE, &col)))
        goto done;
    IMMDeviceCollection_GetCount(col, &n);
    for (i = 0; i < n && !k->ok; i++) {
        IMMDevice *dev = NULL;
        IPropertyStore *ps = NULL;
        PROPVARIANT pv;
        LPWSTR id = NULL;
        WCHAR inst[400];
        char name[128] = "?";
        GUID c;
        int match = 0;
        if (FAILED(IMMDeviceCollection_Item(col, i, &dev)))
            continue;
        PropVariantInit(&pv);
        if (SUCCEEDED(IMMDevice_OpenPropertyStore(dev, STGM_READ, &ps)) &&
            SUCCEEDED(IPropertyStore_GetValue(ps, &s_keyName, &pv)) && pv.vt == VT_LPWSTR)
            WideCharToMultiByte(CP_UTF8, 0, pv.pwszVal, -1, name, sizeof(name), NULL, NULL);
        PropVariantClear(&pv);
        if (ps)
            IPropertyStore_Release(ps);
        if (SUCCEEDED(IMMDevice_GetId(dev, &id)) && id) {
            _snwprintf(inst, 400, L"SWD\\MMDEVAPI\\%s", id);
            inst[399] = 0;
            if (haveC && containerOfInstance(inst, &c) && !memcmp(&c, &want, sizeof(GUID)))
                match = 1;
            CoTaskMemFree(id);
        }
        if (!match && !o->other && (strstr(name, "DualSense") || strstr(name, "Wireless Controller")))
            match = 2;
        if (!s_listed)
            logLevel(5, "PADSPK: render endpoint %u: %s%s\n", i, name, match ? " (the pad's)" : "");
        if (match) {
            lstrcpynA(k->name, name, sizeof(k->name));
            if (spkOpen(k, dev))
                logMsg("PADSPK: player %i's pad (%s, container %s): endpoint \"%s\" by its %s, %i Hz, %i channel(s), %s; "
                       "the sound goes to %s", o->player + 1, o->kind == PADHID_DS4 ? "DualShock 4" : "DualSense", gt, name,
                       match == 1 ? "container id" : "name", k->rate, k->channels, k->isFloat ? "float" : "16 bit",
                       k->channels >= 4 ? "channels 1 / 2 (speaker / headset), the haptics to 3 / 4" :
                       "every channel");
        }
        IMMDevice_Release(dev);
    }
    s_listed = 1;
done:
    if (col)
        IMMDeviceCollection_Release(col);
    if (en)
        IMMDeviceEnumerator_Release(en);
    if (!k->ok)
        logMsg("PADSPK: player %i's pad (%s, container %s): no audio endpoint of its own: nothing is played on the pad "
               "path (never another device); the motors instead", o->player + 1, o->kind == PADHID_DS4 ? "DualShock 4" :
               "DualSense", haveC ? gt : "unknown");
    return k->ok;
}

/* ---- the workers ---- */

/* the log, once a second while something is sent (level 5): what really goes to the coils, after every setting */
static void outStat(HAPTOUT *o, const float *f, int n, double ms)
{
    DWORD now = GetTickCount();
    int i;
    if (!o->statT || now - o->statT > 1500) {       /* (the first one, or after a silence) */
        o->statT = now ? now : 1;
        o->sq[0] = o->sq[1] = o->worst = 0.0;
        o->top = 0.0f;
        o->nFr = o->nRep = 0;
    }
    for (i = 0; i < 2 * n; i++) {
        float a = fabsf(f[i]);
        o->sq[i & 1] += (double)f[i] * f[i];
        o->top = a > o->top ? a : o->top;
    }
    o->nFr += (unsigned)n;
    o->nRep++;
    o->worst = ms > o->worst ? ms : o->worst;
    if (now - o->statT < 1000)
        return;
    logLevel(5, "PADHAPT: player %i: %u %s in %u ms, sent rms left %.3f right %.3f, peak %.2f, longest write %.1f ms\n",
             o->player + 1, o->nRep, o->bt ? "report(s) 0x32" : "block(s)", (unsigned)(now - o->statT),
             sqrt(o->sq[0] / o->nFr), sqrt(o->sq[1] / o->nFr), o->top, o->worst);
    o->sq[0] = o->sq[1] = o->worst = 0.0;
    o->top = 0.0f;
    o->nFr = o->nRep = 0;
    o->statT = now;
}

static void btLoop(HAPTOUT *o)
{
    unsigned char buf[1024];
    signed char pcm[64];
    float f[64];
    unsigned char counter = 0;
    HANDLE dev = INVALID_HANDLE_VALUE, timer;
    LARGE_INTEGER fr, now, next;
    int i, tail = -1, send, deep, on = 0;
    if (!o->sink) {
        dev = CreateFileA(o->path, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE, NULL, OPEN_EXISTING, 0, NULL);
        if (dev == INVALID_HANDLE_VALUE) {
            logWarn("PADHAPT: player %i's DualSense can't be opened for the haptics (error %lu): the motors instead",
                    o->player + 1, GetLastError());
            InterlockedExchange(&o->live, -1);
            return;
        }
    }
    InterlockedExchange(&o->live, 1);
    timer = CreateWaitableTimerExW(NULL, NULL, 0x00000002 /* CREATE_WAITABLE_TIMER_HIGH_RESOLUTION */,
                                   TIMER_ALL_ACCESS);
    QueryPerformanceFrequency(&fr);
    QueryPerformanceCounter(&next);
    for (;;) {
        DWORD n = 0;
        fxTake(o->player, f, 32, &send, &deep);
        if (o->stop && tail < 0)
            tail = on ? 3 : 0;              /* (the end: three reports of silence, then the handle closed) */
        if (tail == 0)
            break;
        if (tail > 0) {
            memset(f, 0, sizeof(f));
            tail--;
            send = 1;
        }
        on = send;
        if (o->sink) {
            sinkFrames(f, 32, 1);
            if (send)
                outStat(o, f, 32, 0.0);
        } else if (send) {
            int len;
            LARGE_INTEGER w0, w1;
            QueryPerformanceCounter(&w0);
            for (i = 0; i < 64; i++)
                pcm[i] = toS8(f[i]);
            len = padHidHapticsReport(counter++, pcm, buf, 547);    /* (the pad's Bluetooth output report length,
                                                                     * HIDP_CAPS) */
            if (len <= 0 || !WriteFile(dev, buf, (DWORD)len, &n, NULL)) {
                logWarn("PADHAPT: player %i: the haptics report can't be written (error %lu): stopped, the motors "
                        "instead", o->player + 1, GetLastError());
                InterlockedExchange(&o->live, -1);
                break;
            }
            o->sent++;
            QueryPerformanceCounter(&w1);
            outStat(o, f, 32, (double)(w1.QuadPart - w0.QuadPart) * 1000.0 / (double)fr.QuadPart);
            if (!o->logged) {
                o->logged = 1;
                logLevel(5, "PADHAPT: player %i: report 0x32, %i bytes: %02x %02x %02x %02x %02x %02x %02x %02x %02x "
                         "%02x %02x %02x %02x | pcm %02x %02x %02x %02x .. | crc %02x %02x %02x %02x\n", o->player + 1,
                         len, buf[0], buf[1], buf[2], buf[3], buf[4], buf[5], buf[6], buf[7], buf[8], buf[9], buf[10],
                         buf[11], buf[12], buf[13], buf[14], buf[15], buf[16], buf[138], buf[139], buf[140], buf[141]);
            }
        }
        if (deep && !o->stop && !o->sink) {     /* idle: no report until something happens */
            WaitForSingleObject(o->wake, 50);
            QueryPerformanceCounter(&next);
            continue;
        }
        next.QuadPart += fr.QuadPart * 32 / HAPT_RATE;          /* 10.67 ms a report */
        QueryPerformanceCounter(&now);
        if (next.QuadPart < now.QuadPart - fr.QuadPart / 20)    /* (more than 50 ms late: start again, no burst) */
            next = now;
        if (next.QuadPart > now.QuadPart) {
            LONGLONG wait = (next.QuadPart - now.QuadPart) * 10000000 / fr.QuadPart;    /* 100 ns units */
            if (timer) {
                LARGE_INTEGER due;
                due.QuadPart = -wait;
                SetWaitableTimer(timer, &due, 0, NULL, NULL, FALSE);
                WaitForSingleObject(timer, 100);
            } else
                Sleep((DWORD)(wait / 10000));
        }
    }
    if (timer)
        CloseHandle(timer);
    if (dev != INVALID_HANDLE_VALUE)
        CloseHandle(dev);
}

/* the next sample at 3000 Hz (USB) */
static void usbNext(HAPTOUT *o, int *send, int *deep)
{
    int c;
    if (o->blkPos >= 16) {
        fxTake(o->player, o->blk, 16, send, deep);
        if (*send)
            outStat(o, o->blk, 16, 0.0);
        o->blkPos = 0;
    }
    for (c = 0; c < 2; c++) {
        memmove(o->hist[c], o->hist[c] + 1, 3 * sizeof(float));
        o->hist[c][3] = o->blk[2 * o->blkPos + c];
    }
    o->blkPos++;
}

/* n frames of the endpoint's own format: the speaker's sounds on channels 1 / 2 (every channel of an endpoint without
 * four), the haptics on 3 / 4; 1 while the speaker sounds */
static int usbFill(HAPTOUT *o, BYTE *buf, UINT32 n, int coils, int *send, int *deep)
{
    const SPK *k = &o->spk;
    int quad = k->channels >= 4, c, on = 0;
    float spk[256];
    UINT32 f, at = 256;
    memset(buf, 0, (size_t)n * k->channels * (k->bits / 8));
    for (f = 0; f < n; f++) {
        float out[4] = {0, 0, 0, 0}, t = (float)o->frac;
        if (g_modern.padSpeaker) {
            if (at >= 256) {
                at = 0;
                EnterCriticalSection(&s_cs[o->player]);
                if (GetTickCount() - (DWORD)s_beat > 300)   /* (the game's thread stands still) */
                    pspkStop(&o->mix);
                on |= pspkRender(&o->mix, k->rate, spk, n - f > 256 ? 256 : (int)(n - f));
                LeaveCriticalSection(&s_cs[o->player]);
            }
            out[0] = out[1] = spk[at++];
        }
        if (coils) {
            for (c = 0; c < 2; c++) {           /* (Catmull-Rom between the middle two samples) */
                const float *h = o->hist[c];
                out[2 + c] = h[1] + 0.5f * t * (h[2] - h[0] + t * (2.0f * h[0] - 5.0f * h[1] + 4.0f * h[2] - h[3] +
                             t * (3.0f * (h[1] - h[2]) + h[3] - h[0])));
            }
            o->frac += (double)HAPT_RATE / (double)k->rate;
            while (o->frac >= 1.0) {
                o->frac -= 1.0;
                usbNext(o, send, deep);
            }
        }
        for (c = 0; c < (quad ? 4 : k->channels); c++) {
            float s = quad ? out[c] : out[0];
            s = s > 1.0f ? 1.0f : s < -1.0f ? -1.0f : s;
            if (k->isFloat)
                ((float *)buf)[f * k->channels + c] = s;
            else
                ((short *)buf)[f * k->channels + c] = (short)(s * 32767.0f);
        }
    }
    return on;
}

static void usbLoop(HAPTOUT *o)
{
    SPK *k = &o->spk;
    int com = SUCCEEDED(CoInitializeEx(NULL, COINIT_MULTITHREADED)), send = 0, deep = 0;
    if (spkFind(o)) {
        int coils = k->channels >= 4 && o->kind == PADHID_DUALSENSE, sounds = 0;
        if (!coils)
            logMsg("PADHAPT: player %i's pad: its audio endpoint has %i channel(s), the voice coils need the DualSense's "
                   "four: the motors instead", o->player + 1, k->channels);
        InterlockedExchange(&o->live, coils ? 1 : -1);
        InterlockedExchange(&o->spkOk, 1);
        o->blkPos = 16;
        while (!o->stop) {
            UINT32 pad = 0, want;
            BYTE *buf = NULL;
            if (FAILED(IAudioClient_GetCurrentPadding(k->ac, &pad))) {
                logWarn("PADSPK: player %i's pad endpoint lost: nothing more is played on it until the pad connects "
                        "again", o->player + 1);
                InterlockedExchange(&o->live, -1);
                break;
            }
            want = (UINT32)(k->rate / 40);      /* 25 ms ahead */
            if (want > k->bufFrames)
                want = k->bufFrames;
            if (pad < want && SUCCEEDED(IAudioRenderClient_GetBuffer(k->rc, want - pad, &buf))) {
                want -= pad;
                sounds = usbFill(o, buf, want, coils, &send, &deep);
                IAudioRenderClient_ReleaseBuffer(k->rc, want, 0);
            }
            WaitForSingleObject(o->wake, sounds || (coils && !deep) ? 5 : 50);
        }
    } else
        InterlockedExchange(&o->live, -1);
    InterlockedExchange(&o->spkOk, 0);
    spkClose(k);
    if (com)
        CoUninitialize();
}

static DWORD WINAPI outThread(void *arg)
{
    HAPTOUT *o = (HAPTOUT *)arg;
    if (o->bt || o->sink)
        btLoop(o);
    else
        usbLoop(o);
    return 0;
}

static void outStop(int p)
{
    HAPTOUT *o = s_out[p];
    if (!o)
        return;
    InterlockedExchange(&o->stop, 1);
    if (o->thread) {
        SetEvent(o->wake);
        if (WaitForSingleObject(o->thread, 400) != WAIT_OBJECT_0)
            TerminateThread(o->thread, 0);  /* (a write that hangs: the exit must not wait for it; no lock is held
                                             * during a write) */
        CloseHandle(o->thread);
    }
    if (o->wake)
        CloseHandle(o->wake);
    memFree(o);
    s_out[p] = NULL;
}

/* the output of player p's pad (made at the first use), NULL when the pad has no way for sound of its own */
static HAPTOUT *outOf(int p)
{
    int kind = 0, bt = 0, k2 = 0, b2 = 0;
    const char *path;
    HAPTOUT *o = s_out[p];
    if (s_closed || !g_modern.gamepad)
        return NULL;
    path = padHidPath(modernPadSlot(p), &kind, &bt);
    if (o && (!path || strcmp(o->path, path)))
        outStop(p), o = NULL;
    if (!path)
        return NULL;
    if (o)
        return o;
    if (kind != PADHID_DUALSENSE && (!g_modern.padSpeaker || bt)) {
        if (strcmp(s_noCoils[p], path)) {
            lstrcpynA(s_noCoils[p], path, sizeof(s_noCoils[p]));
            logMsg("PADHAPT: player %i's pad has no voice coils: the motors take the haptics' events", p + 1);
        }
        return NULL;
    }
    fxMake();
    if (!(o = (HAPTOUT *)memCalloc(1, sizeof(HAPTOUT))))
        return NULL;
    lstrcpynA(o->path, path, sizeof(o->path));
    o->player = p;
    o->kind = kind;
    o->bt = bt;
    o->sink = padSinkOn();
    o->other = padHidPath(modernPadSlot(!p), &k2, &b2) != NULL;
    s_out[p] = o;
    InterlockedExchange(&s_beat, (LONG)GetTickCount());
    if (o->sink) {
        sinkOpen();
        if (!padSinkLive()) {               /* (the game's clock: sinkClock in padSpeakerFrame, no thread) */
            o->live = 1;
            return o;
        }
    }
    o->wake = CreateEventA(NULL, FALSE, FALSE, NULL);
    o->thread = o->wake ? CreateThread(NULL, 0, outThread, o, 0, NULL) : NULL;
    if (!o->thread) {
        outStop(p);
        return NULL;
    }
    SetThreadPriority(o->thread, THREAD_PRIORITY_ABOVE_NORMAL);
    logMsg("PADHAPT: player %i's DualSense over %s", p + 1, bt ? "Bluetooth: haptics through report 0x32 (3000 Hz s8 "
           "stereo, 32 frames every 10.67 ms; protocol after SAxense, apps.sdore.me/SAxense)" :
           "USB: haptics through its audio endpoint's channels 3 / 4");
    return o;
}

/* ---- [Controls] PadHaptics: what the game calls (its main thread) ---- */

static int hapticsAllowed(int menu)     /* menu: a menu's tick, felt in the paused race too */
{
    return g_modern.padHaptics && g_modern.gamepad && g_modern.rumble > 0.0f && !s_closed &&
           (GetForegroundWindow() == g_hWnd || padSinkFront()) &&
           (menu || !(gmRaceScreen() && gmpIsGMPIdle()));  /* (paused: a race only; the menus run idle too) */
}

int padHapticsLive(int player)
{
    HAPTOUT *o;
    if (player < 0 || player > 1 || !g_modern.padHaptics || g_modern.rumble <= 0.0f || !(o = outOf(player)))
        return 0;
    return o->live == 1;
}

static void gains(PFXGAIN *g)       /* (the defaults 0.8 / 0.7 / 0.6 / 0.5 are the tuned levels: 1) */
{
    g->master = g_modern.padHapticsVolume / 0.8f;
    g->hits = g_modern.rumble / 0.7f;
    g->road = g_modern.hapticsRoad / 0.6f;
    g->engine = g_modern.hapticsEngine / 0.5f;
}

/* the car of player 0 / 1 now (NULL: none, the menus): every frame */
void padHapticsCar(int player, const PFXCAR *c)
{
    static const PFXCAR none = {0};
    PFXGAIN g;
    if (player < 0 || player > 1 || !padHapticsLive(player))
        return;
    s_car[player] = c ? *c : none;
    s_car[player].run = s_allowed;
    gains(&g);
    EnterCriticalSection(&s_cs[player]);
    pfxSetCar(&s_fx[player], &s_car[player], &g);
    LeaveCriticalSection(&s_cs[player]);
    if (c && s_allowed && s_out[player]->wake)
        SetEvent(s_out[player]->wake);
}

/* the stream to the pad kept running in silence: the countdown and the menus (menu) are short pulses, whose start a
 * sleeping stream may lose */
void padHapticsAwake(int player, int menu, float seconds)
{
    if (player < 0 || player > 1 || !padHapticsLive(player) || !hapticsAllowed(menu))
        return;
    EnterCriticalSection(&s_cs[player]);
    pfxAwake(&s_fx[player], menu, seconds);
    if (!menu)
        s_fx[player].car.run = 1;
    LeaveCriticalSection(&s_cs[player]);
    if (s_out[player]->wake)
        SetEvent(s_out[player]->wake);
}

int padHapticsEvent(int player, int ev, float strength, float side, float front, float seconds)
{
    PFXGAIN g;
    int ok;
    if (player < 0 || player > 1 || strength <= 0.0f || !padHapticsLive(player))
        return 0;
    ok = hapticsAllowed(pfxMenuEvent(ev));
    if (s_sink.ev && s_out[player]->sink)
        fprintf(s_sink.ev, "%.4f,%lld,%i,%s,%.3f,%.2f,%.2f,%i\n", padSinkTime(), s_sink.frames, player + 1,
                pfxEventName(ev), strength, side, front, ok);
    if (!ok)
        return 0;
    gains(&g);
    EnterCriticalSection(&s_cs[player]);
    s_fx[player].gain = g;
    if (!pfxMenuEvent(ev))
        s_fx[player].car.run = 1;
    pfxEvent(&s_fx[player], ev, strength, side, front, seconds);
    LeaveCriticalSection(&s_cs[player]);
    if (s_out[player]->wake)
        SetEvent(s_out[player]->wake);
    if (!pfxAmbientEvent(ev))
        logLevel(6, "PADHAPT: player %i: %s %.2f, side %.2f front %.2f\n", player + 1, pfxEventName(ev), strength, side,
                 front);
    return 1;
}

static int hapticsPlayPcm(int player, PCM *p, float gain)
{
    PFXGAIN g;
    if (p && gain > 0.0f && !hapticsAllowed(0))
        logLevel(5, "PADHAPT: %s not played: %s\n", p->name, !g_modern.padHaptics ? "PadHaptics=0" :
                 g_modern.rumble <= 0.0f ? "Rumble=0" : gmRaceScreen() && gmpIsGMPIdle() ? "the race is paused" :
                 !g_modern.gamepad ? "Gamepad=0" : "the game is not in front");
    if (!p || gain <= 0.0f || player < 0 || player > 1 || !hapticsAllowed(0) || !padHapticsLive(player) || !hapticsOf(p))
        return 0;
    gains(&g);
    EnterCriticalSection(&s_cs[player]);
    s_fx[player].gain = g;
    s_fx[player].car.run = 1;
    pfxWave(&s_fx[player], p->h, p->hn, gain);
    LeaveCriticalSection(&s_cs[player]);
    if (s_out[player]->wake)
        SetEvent(s_out[player]->wake);
    logLevel(5, "PADHAPT: player %i: %s, %i samples at 3000 Hz (%.0f ms), gain %.2f\n", player + 1, p->name, p->hn,
             p->hn * 1000.0 / HAPT_RATE, gain);
    return 1;
}

int padHapticsPlay(int player, const char *key, const unsigned char *wave, unsigned size, float gain)
{
    return hapticsPlayPcm(player, (PCM *)pcmOf(key, wave, size), gain);
}

int padHapticsPlayGame(int player, const char *name, float gain)
{
    return hapticsPlayPcm(player, (PCM *)pcmOf(name, NULL, 0), gain);
}

/* the pads are handed back (padResetAll: the exit, the window's close, the crash filter): silent at once, for good.
 * The crash may have come while a lock was held: at most 40 ms of trying */
void padHapticsSilence(void)
{
    int p, i;
    s_closed = 1;
    s_allowed = 0;
    if (!s_csMade)
        return;
    for (p = 0; p < 2; p++) {
        for (i = 0; i < 20; i++) {
            if (TryEnterCriticalSection(&s_cs[p])) {
                pfxCut(&s_fx[p]);
                if (s_out[p])
                    pspkCut(&s_out[p]->mix);
                LeaveCriticalSection(&s_cs[p]);
                break;
            }
            Sleep(2);
        }
    }
}

/* ---- [Controls] PadSpeaker: the pads' speaker (USB only) ----
 * What the player's own car hits sounds from his pad: the very sound the game plays for it. The responses say what was
 * hit and how hard (padSpeakerNote, padHitSound), which arms the channel that is to sound (snd.c sndChannelTap); when
 * the channel really starts that sound, snd.c calls padSpeakerHit with the volume and the draw of SoundVariety. So a
 * sound the game does not play (it runs already, the effects are off, the object has none) is not heard here either. */

enum { SPK_YES, SPK_NOPAD, SPK_BLUETOOTH };
static const char *const s_spkWhy[] = {"played", "no Sony pad", "not over Bluetooth"};
static char s_btTold[2][512];
static struct { float k; DWORD t; int on; } s_note[2][PADHS_GROUPS];    /* the last contact of a group: its strength */

static int speakerAllowed(void)     /* as hapticsAllowed, without the haptics' own switches */
{
    return g_modern.gamepad && !s_closed && (GetForegroundWindow() == g_hWnd || padSinkFront()) &&
           !(gmRaceScreen() && gmpIsGMPIdle());
}

static int speakerPath(int player)
{
    int kind = 0, bt = 0;
    const char *path = padHidPath(modernPadSlot(player), &kind, &bt);
    if (!path)
        return SPK_NOPAD;
    if (!bt)
        return SPK_YES;
    if (strcmp(s_btTold[player], path)) {
        lstrcpynA(s_btTold[player], path, sizeof(s_btTold[player]));
        logMsg("PADSPK: player %i's pad is connected over Bluetooth: its speaker can be used over USB only, nothing is "
               "played on it", player + 1);
    }
    return SPK_BLUETOOTH;
}

/* 1: the sound goes to the player's pad; *why (may be NULL) says what came of it */
static int speak(int player, const PCM *p, float gain, float pitch, float cutHz, const char **why)
{
    HAPTOUT *o;
    int way;
    const char *none;
    why = why ? why : &none;
    *why = "nothing to play";
    if (!p || gain <= 0.0f || player < 0 || player > 1)
        return 0;
    *why = "the game is paused or not in front";
    if (!speakerAllowed())
        return 0;
    way = speakerPath(player);
    *why = s_spkWhy[way];
    if (way != SPK_YES)
        return 0;
    *why = "no audio endpoint";
    if (!(o = outOf(player)) || (!o->sink && !o->spkOk))
        return 0;
    EnterCriticalSection(&s_cs[player]);
    pspkPlay(&o->mix, p->s, p->n, p->rate, o->sink ? SPK_SINK_RATE : o->spk.rate, pitch, gain > 1.0f ? 1.0f : gain, cutHz);
    LeaveCriticalSection(&s_cs[player]);
    if (o->wake)
        SetEvent(o->wake);
    *why = s_spkWhy[SPK_YES];
    return 1;
}

/* a sound of the caller's (key: its cache name, e.g. "<mod>:<name>") */
int padSpeakerPlay(int player, const char *key, const unsigned char *wave, unsigned size, float gain)
{
    if (!g_modern.padSpeaker || !g_modern.gamepad)
        return 0;
    return speak(player, pcmOf(key, wave, size), gain * sndEffectsGain() * g_modern.padSpeakerVolume, 1.0f, 0.0f, NULL);
}

int padSpeakerPlayGame(int player, const char *name, float gain)
{
    if (!g_modern.padSpeaker || !g_modern.gamepad)
        return 0;
    return speak(player, pcmOf(name, NULL, 0), gain * sndEffectsGain() * g_modern.padSpeakerVolume, 1.0f, 0.0f, NULL);
}

/* the local player whose own car this is, -1 */
static int hitPlayer(const CARPHYS *c)
{
    int p;
    for (p = 0; c && p < 2; p++) {
        struct COLLOBJ *o = collActiveCar(p);
        if (o && racerPhys(o) == c)
            return p;
    }
    return -1;
}

static float hitStrength(const CARPHYS *c, int kind, float kmh)
{
    if (kmh < 0.0f)                 /* (gamepad.c contact: the car's own speed) */
        kmh = sqrtf(c->rb.vel[0] * c->rb.vel[0] + c->rb.vel[1] * c->rb.vel[1] + c->rb.vel[2] * c->rb.vel[2]) * 3.6f;
    return padHitStrength(kind, kmh);
}

/* a contact the game answered (gamepad.c padContact / padContactProp, carphys.c): kept for the car's own hit sounds */
void padSpeakerNote(const CARPHYS *c, int kind, float kmh)
{
    int p, g = kind == PADHIT_CAR ? PADHS_CAR : kind == PADHIT_WALL ? PADHS_LEVEL : kind == PADHIT_PERSON ||
               kind == PADHIT_DOG || kind == PADHIT_GUARD || kind == PADHIT_ROADCAR ? PADHS_OBJECT : -1;
    float k;
    DWORD now;
    if (!g_modern.padSpeaker || !g_modern.gamepad || g < 0 || (p = hitPlayer(c)) < 0)
        return;
    now = GetTickCount();
    k = hitStrength(c, kind, kmh);
    if (!s_note[p][g].on || now - s_note[p][g].t > 150 || k > s_note[p][g].k)
        s_note[p][g].k = k;
    s_note[p][g].t = now;
    s_note[p][g].on = 1;
}

/* the thing hit has a sound of its own, sound index of ch: heard from the pad when it starts within ms */
void padHitSound(const CARPHYS *c, SNDCHAN *ch, int index, int kind, float kmh, int ms)
{
    int p;
    if (g_modern.padSpeaker && g_modern.gamepad && ch && (p = hitPlayer(c)) >= 0)
        sndChannelTap(ch, index, p, hitStrength(c, kind, kmh), ms);
}

/* the player's car is about to play its own sound of a hit (carsnd.c): from the pad too when such a contact was noted
 * just now - so a landing, which plays the level's hit sounds as well, stays the PC's, and so does a wall only brushed */
void padHitCarSound(const CARPHYS *c, SNDCHAN *ch, int index, int group)
{
    int p;
    if (g_modern.padSpeaker && g_modern.gamepad && ch && (p = hitPlayer(c)) >= 0 && s_note[p][group].on &&
        GetTickCount() - s_note[p][group].t <= 150 && (group != PADHS_LEVEL || s_note[p][group].k > 0.0f))
        sndChannelTap(ch, index, p, s_note[p][group].k, 500);
}

/* snd.c: an armed sound has started; dB its volume in the game without the distance, pitch / gain / cutHz SoundVariety's */
void padSpeakerHit(int player, SNDCHAN *ch, int index, float k, float dB, float pitch, float gain, float cutHz)
{
    const char *name = NULL, *why = "no file";
    char key[80];
    const PCM *p = NULL;
    unsigned sig = 0, size = 0;
    int i;
    sndChannelFile(ch, index, NULL, &sig, NULL, &name);
    if (name) {                     /* (by its source too: the mods' live reload) */
        unsigned char *d = NULL;
        _snprintf(key, sizeof(key), "%s#%08x", name, sig);
        key[sizeof(key) - 1] = 0;
        for (i = 0; i < s_nCache && _stricmp(s_cache[i].name, key); i++)
            ;
        if (i == s_nCache)
            d = sndGameSoundFile(name, &size);
        if (i < s_nCache || d)
            p = pcmOf(key, d, size);
        memFree(d);
    }
    /* (not times the effects' volume, which is the PC's: the small speaker has a key of its own) */
    gain *= pspkHitGain(k) * powf(10.0f, dB / 20.0f) * g_modern.padSpeakerVolume;
    speak(player, p, gain, pitch, cutHz, p ? &why : NULL);
    if (s_sink.hit)
        fprintf(s_sink.hit, "%.4f,%i,%s,%s,%.3f,%.3f,%.3f,%s\n", padSinkTime(), player + 1, sndChannelName(ch),
                name ? name : "", k, gain, pitch, why);
    logLevel(5, "PADSPK: player %i hit: %s / %s, strength %.2f, gain %.2f, pitch %.2f: %s\n", player + 1, sndChannelName(ch),
             name ? name : "-", k, gain, pitch, why);
}

/* a shot's impact (burst.c 0x52dcd0): on the coils a light crack for a guard's, a heavier double knock for the Btr
 * tower's, by the distance (full to 8 m, none from 40 m) and from its side; on the own car a sharp sting from the
 * shooter's side. shooter: NULL when it is not known (a network client) - the impact lies behind the car then */
void padSpeakerShot(SNDCHAN *bullet, int first, const float *point, struct COLLOBJ *hitCar, const struct R3DINST *shooter)
{
    int p, tower = shooter && !_strnicmp(shooter->name, "Btr", 3);
    (void)bullet, (void)first;      /* (the pad's speaker had the shots' sound until 2026-11-15) */
    if (!g_modern.gamepad || !g_modern.padHaptics)
        return;
    for (p = 0; p < 2; p++) {
        RACECAR *rc = racersPlayerCar(p);
        struct COLLOBJ *own = NULL;
        float d, g, v[3], l, side, front, sign = 1.0f;
        int k, okh, hit;
        if (!rc || !rc->matrix)
            continue;
        racerCar(rc->index, NULL, NULL, NULL, &own);
        hit = hitCar && hitCar == own;
        for (k = 0; k < 3; k++)
            v[k] = point[k] - rc->matrix[12 + k];
        d = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        g = hit ? 1.0f : d <= 8.0f ? 1.0f : d >= 40.0f ? 0.0f : 1.0f - (d - 8.0f) / 32.0f;
        if (g <= 0.0f)
            continue;
        if (hit && shooter)
            for (k = 0; k < 3; k++)
                v[k] = shooter->matrix[12 + k] - rc->matrix[12 + k];
        else if (hit)
            sign = -1.0f;
        l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
        l = l > 0.05f ? sign / l : 0.0f;
        side = (v[0] * rc->matrix[0] + v[1] * rc->matrix[1] + v[2] * rc->matrix[2]) * l * PAD_RIGHT_SIGN;
        front = (v[0] * rc->matrix[8] + v[1] * rc->matrix[9] + v[2] * rc->matrix[10]) * l;
        okh = padHapticsEvent(p, hit ? PFXE_BULLET : tower ? PFXE_TOWERSHOT : PFXE_SHOT, g * g, side, front, 0.0f);
        logLevel(5, "PADSPK: impact at %.1f m from player %i's car%s: gain %.2f, haptics %s\n", d, p + 1,
                 hit ? " (hit)" : "", g, okh ? "played" : "none");
    }
}

/* the frame (gamepad.c padFrame): what is allowed now; the test sink's sound by the game's clock */
void padSpeakerFrame(void)
{
    int p;
    InterlockedExchange(&s_beat, (LONG)GetTickCount());
    s_allowed = hapticsAllowed(0);
    if (g_modern.padSpeaker && speakerAllowed() && gmRaceScreen())
        for (p = 0; p < 2; p++)                 /* (its endpoint open before the first hit) */
            if (collActiveCar(p) && speakerPath(p) == SPK_YES)
                outOf(p);
    if (!s_csMade)
        return;
    for (p = 0; p < 2; p++) {
        if (s_out[p] && !padHidPath(modernPadSlot(p), &(int){0}, &(int){0}))
            outStop(p);                         /* (the pad is gone) */
        if (!s_out[p])
            continue;
        s_car[p].run = s_allowed;
        EnterCriticalSection(&s_cs[p]);
        s_fx[p].car.run = s_allowed;
        if (!s_allowed && !hapticsAllowed(1))       /* (the background) */
            pfxStop(&s_fx[p]);
        if (!speakerAllowed())
            pspkStop(&s_out[p]->mix);
        LeaveCriticalSection(&s_cs[p]);
        if (s_out[p]->sink) {
            const PFXCAR *c = &s_car[p];
            if (s_sink.car)
                fprintf(s_sink.car, "%.4f,%i,%i,%.2f,%s,%s,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.2f,%.3f,%.2f,%.2f,%i,%i,%.2f,"
                        "%.2f,%.2f,%.2f,%i,%i,%i,%i,%i,%i\n", padSinkTime(), p + 1, c->run, c->speed, pfxSurfName(c->side[0].surf),
                        pfxSurfName(c->side[1].surf), c->side[0].contact, c->side[1].contact, c->side[0].spin,
                        c->side[1].spin, c->side[0].lock, c->side[1].lock, c->side[0].drift, c->side[1].drift, c->water,
                        c->revs, c->throttle, c->engine, c->boost, c->rain, c->wind, c->frontV[0], c->frontV[1],
                        c->frontLevel[0], c->frontLevel[1], c->frontHz[0], c->frontHz[1], c->rearOnly,
                        pfxStreaming(&s_fx[p]));
            if (p == (s_out[0] ? 0 : 1))
                sinkSpeaker(p);
            if (!padSinkLive() && p == (s_out[0] ? 0 : 1)) {
                long long want = (long long)(padSinkTime() * HAPT_RATE) - s_sink.frames;
                while (want > 0) {
                    float b[64];
                    int n = want > 32 ? 32 : (int)want, send, deep;
                    fxTake(p, b, n, &send, &deep);
                    sinkFrames(b, n, s_out[p]->bt);
                    want -= n;
                }
            }
        }
    }
}

void padSpeakerTerm(void)
{
    int i;
    for (i = 0; i < 2; i++) {
        outStop(i);
        s_noCoils[i][0] = 0;
        if (s_csMade)
            pfxInit(&s_fx[i], 1u + (unsigned)i);
    }
    sinkHeader();
    if (s_sink.wav)
        fclose(s_sink.wav);
    if (s_sink.ev)
        fclose(s_sink.ev);
    if (s_sink.car)
        fclose(s_sink.car);
    if (s_sink.spk)
        fclose(s_sink.spk);
    if (s_sink.hit)
        fclose(s_sink.hit);
    memset(&s_sink, 0, sizeof(s_sink));
    for (i = 0; i < s_nCache; i++) {
        memFree(s_cache[i].s);
        memFree(s_cache[i].h);
    }
    s_nCache = 0;
    memset(s_note, 0, sizeof(s_note));
    memset(s_btTold, 0, sizeof(s_btTold));
    s_closed = 0;
}
