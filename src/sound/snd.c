/* Sound effects (SND, 0x492000 - 0x497000): the sound driver started by game event 10 (0x4833e0 with the
 * Sound/SndDriver device), the sounds' folder (0x496610: SoundPath), and the channel layer "SNM" (0x4941d0 -
 * 0x495a80): channels made of the database's SNCH objects (0x4954e0), each playing one of its SOND children's sounds
 * at a time (0x4944e0) on a millisecond clock (0x4949f0) advanced once a frame (0x4942b0): start offset, loop count
 * and pause, the queued / following sound, fades from and to -20 dB, volumes in dB (0x494e50: the sound's + the
 * distance's + the channel's + the master), the software distance attenuation and pan of point sources (0x494ac0,
 * 0x494ce0), the pause (0x4944d0) and the sound / channel tables snd.ini / chn.ini (0x484110 / 0x484030). The
 * sounds are "virtual": a channel has a DirectSound buffer only while it is audible and starts it at the clock's
 * byte position. research\reimpl\race_sounds.md has the map.
 * The sound files are found in the SoundPath folders (0x496710) by the name with the driver's extension "wav"
 * (0x4965b0); the DVD release ships them as <name>.au (RIFF WAVE files too), the Steam release as <name>.wav in its
 * pack.
 *
 * Interim:
 *  - DirectSound 3D (rebuilt 2026-11-16): the driver starts with 3D (0x4833e0 -> 0x492c20(.., 1, 0): the primary
 *    buffer with DSBCAPS_CTRL3D, its listener, distance factor 1, 0x4937b0 rolloff 0.25); the switch 0x569604
 *    (0x495980: the map hook 0 sets it off in the split screen modes 9 / 10, on otherwise; hook 0xe on) gives a point
 *    channel's (kind 1 / 2) sounds that are not 2D entry flag 4 (0x4956d0) and their files file flag 0x10: buffers
 *    with DSBCAPS_CTRL3D | DSBCAPS_MUTE3DATMAXDISTANCE (0x492fe0: 0x20090) made in mode DISABLE (0x4960e0), set to
 *    NORMAL with the channel's minimum / maximum distance when a channel takes one (0x494980); such a channel is
 *    heard within its maximum distance of the main listener (0x494ac0), gets its position and velocity deferred
 *    (0x494c70) and no software attenuation or pan (0x494ce0); the listener is the main view's camera (0x495090 /
 *    0x4938b0: its place, front = -z row, top = y row, no velocity), the deferred settings committed every 0.05 s
 *    (0x493d80). Not rebuilt: the cone of kind 1 (no such channel is made); rebuild only: a stereo file that a 3D
 *    buffer needs is mixed down to mono (DirectSound 3D takes mono buffers only), a file that cannot have a 3D
 *    buffer plays on the software path;
 *  - the reverb FX (rebuilt 2026-11-17, CUT_CONTENT B2): a channel with SNCH flag 0x10 (channel flag 8) loads its
 *    files with file flag 0x20, whose buffers are made with DSBCAPS_CTRLFX (0x492fe0: record flag 0x10); the car code
 *    asks for a preset (0x494190: 0xe while the car is in a `car_tunnel` volume, -1 outside), and the channel puts
 *    the I3DL2 reverb of the table 0x5690e0 on its buffer or takes it off (0x4941d0 -> 0x493db0: only while the
 *    buffer is stopped, as DirectSound's SetFX allows; once a preset is on, another is not swapped in). No shipped
 *    SNCH has the flag, so in the original it never sounds. Rebuild only: DirectSound can't duplicate an FX buffer,
 *    so the further buffers of an FX file are new buffers made from a kept copy of the PCM (the original's
 *    duplicate would fail, "Generic error in snd8Dupe()"); a file too short for an FX buffer (DirectSound's 150 ms)
 *    gets a plain one. [Restored] TunnelReverb=1 (src\game\carsnd.c: the player cars' channels made as if their
 *    SNCH had the flag, on levels with `car_tunnel` volumes) keeps the reverb on such a buffer whenever it is
 *    stopped and fades its level (lRoom) in / out over 0.5 s on entering / leaving instead of the on / off at the
 *    next start (chanFxFade). The SDL3 / Linux build's mixer has its own I3DL2 approximation (src\sound\sndmix.c);
 *  - a file record is found by name only: the private records of channel flag 0x10000000 (file flag 1), the
 *    quality classes (file flags 0x40 / 0x80 / 0x100, SoundQuality 0x495b60) and reloading (0x496000 / 0x496080)
 *    are not rebuilt; the files stay loaded until the driver ends; the finished duplicates' collection (0x496290)
 *    is not needed, a channel frees its buffer itself (0x496210);
 *  - Use_Sound off: channels are still made, a play request only stops the channel (the original stops every
 *    channel and unloads the files, 0x4836e0);
 *  - the tables: the original reads `snd.dat` / `chn.dat` of the Sound folder through CRSGame20.dll's
 *    CRSSoundDatRead (0x148235c, not rebuilt); here the shipped chunk files snd.ini / chn.ini (list 0x260 of
 *    0x4061 name, 0x3063 volume, 0x3064 enabled) are parsed directly;
 *  - destroying a free channel (kind 0) when its sound ends (0x4942b0) is left out: no such channel is made. */
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <float.h>                  /* _finite (MSVC) */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "tio.h"
#include "mod.h"
#include "geom.h"
#include "frustum.h"
#include "collide.h"
#include "r3dobj.h"
#include "r3dscene.h"
#include "modern.h"
#include "modfs.h"
#include "placeholder.h"
#include "carsnd.h"                 /* g_sndI3dl2Presets (0x5690e0) */
#include "sndpriv.h"
#include "sndmix.h"
#include "gmp.h"
#include "gamepad.h"
#ifndef RCRE_PLAT_SDL
#include "dsoft.h"
#include "sndwatch.h"
#endif
#ifndef DSERR_BUFFERLOST               /* (the SDL build's subset of dsound.h; its mixer never answers these) */
#define DSERR_BUFFERLOST ((HRESULT)0x88780096)
#endif
#ifndef DSERR_NODRIVER
#define DSERR_NODRIVER ((HRESULT)0x88780078)
#endif
#ifndef DSBSTATUS_BUFFERLOST
#define DSBSTATUS_BUFFERLOST 2
#endif

static IDirectSound8 *s_ds;         /* the driver (0x14823a8 set when it runs) */
static IDirectSoundBuffer *s_primary;   /* 0x14924bc the primary buffer, made for its volume only (the rebuild mixes
                                         * in DirectSound's secondary buffers) */
static SNDWAVE s_waves[SND_WAVES];  /* 0x14929d0 */
static int s_nWaves;                /* 0x14929c0 */
static SNDCHAN *s_chan[SND_CHANNELS];
static int s_on = 1;                /* 0x14823ac Use_Sound */
static float s_master;              /* 0x14929b8 dB: (SoundVolume - 100) * 0.2 */
static int s_paused;                /* 0x1492998 */
static DWORD s_lastTime;            /* 0x14929a0 */
static int s_nListeners;            /* 0x14928d4 */
static int s_listener;              /* 0x14928d0 the main one */
static float s_lisPos[SND_LISTENERS][3];    /* 0x14928d8 */
static float s_lisAxis[SND_LISTENERS][3];   /* 0x1492810 the camera matrix's first row (0x406640) */
static int s_3d = 1;                /* 0x569604 the 3D switch (0x495980 / 0x495990; 1 in the data) */
static int s_3dDrv;                 /* 0x569080 the driver was started with 3D (0x492c20's third argument) */
static IDirectSound3DListener *s_lis3d;     /* 0x14924c4 the primary buffer's listener */
static float s_commit;              /* 0x149299c the time to the next commit of the deferred 3D settings */
static int s_3dLog = -1;            /* rebuild only: the test aid RCCARSRE_SND3DLOG */
static double s_3dLogT;

/* rebuild only: every DirectSound call's result is checked; a failing call site is logged once. With the
 * environment variable RCCARSRE_SNDDIAG set, every buffer start (channel, file, byte position, the volume and pan
 * actually set, in 1/100 dB) and the frame update's time are logged too (sndDiag). */
static int s_diag = -1;

int sndDiag(void)
{
    if (s_diag < 0)
        s_diag = getenv("RCCARSRE_SNDDIAG") != NULL;
    return s_diag;
}

static int s_lost;                  /* rebuild only: the driver's device is gone (sndRevive) */

static HRESULT dsCheck(HRESULT hr, int site, const char *what)
{
    static unsigned char seen[16];
    if (hr == DSERR_BUFFERLOST || hr == DSERR_NODRIVER)
        s_lost = 1;
    if (FAILED(hr) && site >= 0 && site < 16 && !seen[site]) {
        seen[site] = 1;
        logErr("SND: DirectSound %s failed (0x%08x)", what, (unsigned)hr);
    }
    return hr;
}

static IDirectSoundBuffer *primary(void);
#ifndef RCRE_PLAT_SDL
static void rvClose(void);          /* (rebuild only: the Win32 build's own reverb, see rvPump) */
#endif

const SNDWAVE *sndWaves(void)       /* (sndfx.c: a file's index) */
{
    return s_waves;
}

/* rebuild only: DirectSound, as the original; with one of the [Sound] keys on (or the capture sink) our own mixer
 * behind the same interfaces (dsoft.c). The SDL build always has its mixer. */
static HRESULT driverCreate(IDirectSound8 **ds)
{
    int fx = sfxWanted();
#ifndef RCRE_PLAT_SDL
    if (fx || sndCapOn()) {
        HRESULT hr = dsoftCreate(ds);
        if (SUCCEEDED(hr)) {
            sfxStart(fx);
            return hr;
        }
        logErr("SND: the own mixer can't be started, DirectSound instead");
        if (sndCapOn())
            return hr;              /* (a test run never opens a device) */
    }
    return DirectSoundCreate8(NULL, ds, NULL);
#else
    HRESULT hr;
    if (sndCapOn()) {
        logErr("SND: RCCARSRE_SNDCAP is for the Win32 build; no sound");
        return (HRESULT)0x80004005L;    /* E_FAIL */
    }
    hr = DirectSoundCreate8(NULL, ds, NULL);
    if (SUCCEEDED(hr))
        sfxStart(fx);
    return hr;
#endif
}

/* the mixer's voice of a buffer (NULL with DirectSound) */
static SMBUF *voiceOf(IDirectSoundBuffer *b)
{
#ifndef RCRE_PLAT_SDL
    return (SMBUF *)dsoftVoice(b);
#else
    return b ? b->sm : NULL;
#endif
}

/* rebuild only: the clock of the channels (the wall clock; with the capture sink the game's own) */
static DWORD sndClock(void)
{
    return sndCapOn() ? sndCapClock() : platTicksMs();
}

/* @ 0x4833e0 (the DirectSound part)  the driver on the default device */
int sndInit(void)
{
    int v;
    if (s_ds)
        return 1;
    if (cfgGetInt(NULL, "SND_Init", &v) && v == 0)
        return 1;
    if (FAILED(driverCreate(&s_ds))) {
        s_ds = NULL;
        logErr("SND: DirectSound can't be started");
        return 1;                               /* the game runs without sound */
    }
    if (FAILED(IDirectSound8_SetCooperativeLevel(s_ds, g_hWnd, DSSCL_PRIORITY))) {
        IDirectSound8_Release(s_ds);
        s_ds = NULL;
        return 1;
    }
    s_3dDrv = 1;                                /* 0x4833e0: 0x492c20(.., 1, 0) */
    primary();
    g_sceneSoundHook = soundObjHook;            /* 0x48355b: 0x710f24 = 0x483b00 */
    sndSettings();
#ifndef RCRE_PLAT_SDL
    if (!sndCapOn())
        sndWatchStart();
#endif
    return 1;
}

/* the wave files' buffers given back; their records stay */
static void wavesRelease(void)
{
    int i, j;
    for (i = 0; i < s_nWaves; i++) {
        memFree(s_waves[i].fxPcm);
        s_waves[i].fxPcm = NULL;
        for (j = SND_BUFFERS - 1; j >= 0; j--) {
            if (s_waves[i].fx[j]) {
                IDirectSoundFXI3DL2Reverb_Release(s_waves[i].fx[j]);
                s_waves[i].fx[j] = NULL;
            }
            if (s_waves[i].b3d[j]) {
                IDirectSound3DBuffer_Release(s_waves[i].b3d[j]);
                s_waves[i].b3d[j] = NULL;
            }
            if (s_waves[i].buf[j]) {
                IDirectSoundBuffer_Release(s_waves[i].buf[j]);
                s_waves[i].buf[j] = NULL;
            }
        }
    }
}

void sndTerm(void)
{
    int i;
#ifndef RCRE_PLAT_SDL
    sndWatchStop();
#endif
    g_sceneSoundHook = NULL;                    /* 0x483588 */
    for (i = 0; i < SND_CHANNELS; i++)
        if (s_chan[i])
            sndChannelStopNow(s_chan[i]);
    wavesRelease();
    s_nWaves = 0;
    if (s_lis3d)                                /* 0x492e50 */
        IDirectSound3DListener_Release(s_lis3d);
    s_lis3d = NULL;
#ifndef RCRE_PLAT_SDL
    rvClose();
#endif
    if (s_primary) {
        /* (rebuild only) The primary buffer's volume is Windows' own volume of the game (its line in the volume
         * mixer), and Windows remembers it for the exe: a game that ended while it was silent (in the background
         * with BackgroundSound=0, or run with -mute) started every later run at 0 (user, 2026-11-18: no sound at
         * all). It is put back to the master before the driver closes. */
        IDirectSoundBuffer_SetVolume(s_primary, (LONG)((float)(g_modern.masterVolume - 100) * 0.2f * 100.0f));
        IDirectSoundBuffer_Release(s_primary);
    }
    s_primary = NULL;
    sfxEnd();
    if (s_ds)
        IDirectSound8_Release(s_ds);
    s_ds = NULL;
}

/* @ 0x4836e0 (the effects' part)  Use_Sound, SoundVolume: the master in dB (0x495a60), (v - 100) * 0.2 */
void sndSettings(void)
{
    int v, i;
    if (cfgGetInt("Sound", "Use_Sound", &v))
        s_on = v != 0;
    if (cfgGetInt("Sound", "SoundVolume", &v))
        s_master = ((float)v - 100.0f) * 0.2f;
    for (i = 0; i < SND_CHANNELS; i++)          /* (rebuild: the playing channels take the new master at once) */
        if (s_chan[i])
            s_chan[i]->lastVol = -1000.0f;
    logLevel(5, "SND: effects %s, master %.1f dB\n", s_on ? "on" : "off", s_master);
}

/* @ 0x495a60  the master in dB (the pause menu's sound volume slider, 0x4c87b0: (v - 100) * 0.2); a playing
 * channel takes it the next time its own volume changes */
void sndSetMaster(float dB)
{
    s_master = dB;
}

static IDirectSoundBuffer *primary(void)
{
    DSBUFFERDESC d;
    if (s_primary || !s_ds)
        return s_primary;
    memset(&d, 0, sizeof(d));
    d.dwSize = sizeof(d);
    d.dwFlags = DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRLVOLUME;
    if (s_3dDrv)                                /* 0x492c20: 0x95 with 3D */
        d.dwFlags |= DSBCAPS_CTRL3D;
    if (FAILED(IDirectSound8_CreateSoundBuffer(s_ds, &d, &s_primary, NULL)))
        s_primary = NULL;
    if (s_primary && s_3dDrv && !s_lis3d) {     /* 0x492c20: its listener, distance factor 1 (0x4a26b0's driver
                                                 * record + 0xc); 0x4833e0 -> 0x4937b0: rolloff 0.25 */
        if (FAILED(IDirectSoundBuffer_QueryInterface(s_primary, &IID_IDirectSound3DListener, (void **)&s_lis3d)))
            s_lis3d = NULL;
        if (s_lis3d) {
            dsCheck(IDirectSound3DListener_SetDistanceFactor(s_lis3d, 1.0f, DS3D_IMMEDIATE), 8, "SetDistanceFactor");
            dsCheck(IDirectSound3DListener_SetRolloffFactor(s_lis3d, 0.25f, DS3D_IMMEDIATE), 9, "SetRolloffFactor");
        }
        logLevel(5, "SND: DirectSound 3D listener %s\n", s_lis3d ? "ready" : "not available (software path)");
    }
    return s_primary;
}

/* @ 0x4934c0  the master volume in dB on the primary buffer (hundredths, floor -10000); 0 without the driver */
int sndPrimarySetVolume(float dB)
{
    float v;
    IDirectSoundBuffer *b = primary();
    if (g_modern.mute)              /* (modern: the command line's -mute; whatever the sliders say) */
        dB = -100.0f;
    if (!b)
        return 0;
    v = dB * 100.0f;
    if (v < -10000.0f)
        v = -10000.0f;
    {
        HRESULT hr = IDirectSoundBuffer_SetVolume(b, (LONG)v);
        if (FAILED(hr))
            logLevel(2, "SND: the primary buffer's volume can't be set to %.1f dB (0x%08lx)\n", dB, (unsigned long)hr);
        else if (sndDiag())
            logLevel(5, "SNDDIAG: primary volume set to %.1f dB\n", dB);
        return SUCCEEDED(hr);
    }
}

/* @ 0x493510  the primary buffer's volume in dB */
int sndPrimaryGetVolume(float *dB)
{
    LONG v;
    IDirectSoundBuffer *b = primary();
    if (!b || FAILED(IDirectSoundBuffer_GetVolume(b, &v)))
        return 0;
    *dB = (float)v * 0.01f;
    return 1;
}

/* ---- the DirectSound wrappers "snd8" ---- */

/* @ 0x493550  the buffer's volume in dB (floor -100 dB) */
static void snd8SetVolume(IDirectSoundBuffer *b, float dB)
{
    float v = dB * 100.0f;
    if (!b)
        return;
    if (v < -10000.0f)
        v = -10000.0f;
    if (v > 0.0f)                               /* (DirectSound takes no gain; the original's sums never exceed 0) */
        v = 0.0f;
    dsCheck(IDirectSoundBuffer_SetVolume(b, (LONG)v), 0, "SetVolume");
}

/* @ 0x4935b0  the buffer's pan, value * 100 clamped to +-10000 */
static void snd8SetPan(IDirectSoundBuffer *b, float pan)
{
    float v = pan * 100.0f;
    if (!b)
        return;
    if (v < -10000.0f)
        v = -10000.0f;
    else if (v > 10000.0f)
        v = 10000.0f;
    dsCheck(IDirectSoundBuffer_SetPan(b, (LONG)v), 1, "SetPan");
}

/* @ 0x493340 */
static int snd8IsPlaying(IDirectSoundBuffer *b)
{
    DWORD status = 0;
    return b && SUCCEEDED(dsCheck(IDirectSoundBuffer_GetStatus(b, &status), 2, "GetStatus")) &&
           !(status & DSBSTATUS_BUFFERLOST && (s_lost = 1)) && (status & DSBSTATUS_PLAYING);
}

/* ---- the sound files "snm" ---- */

static unsigned rd32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

/* @ 0x495b80 (the file's part; split in three for the mods' live reload)  the file of a sound name: the driver's
 * extension "wav" (0x4965b0), then the DVD's "au"; 0, 1 the one found, 2 none */
static int wavePath(const char *name, char *path)
{
    char file[0x48];
    int i;
    if (phTestMissing(name))        /* (rebuild only: the test aid RCCARSRE_MISSING, src\modern\placeholder.c) */
        return 2;
    for (i = 0; i < 2; i++) {
        _snprintf(file, sizeof(file), "%s.%s", name, i ? "au" : "wav");
        file[sizeof(file) - 1] = 0;
        if (pathMake("Sound", file, path))
            break;
    }
    return i;
}

/* rebuild only: which file a sound name is read from now (the mods' live reload compares it) */
static unsigned waveSig(const char *name)
{
    char path[MAX_PATH];
    int i = wavePath(name, path);
    return i == 2 ? 2u : modsFileSig(path, 1) * 3u + (unsigned)i;
}

/* the file read into the record's own buffer (w->buf[0], NULL when it can't be played) */
/* rebuild only: interleaved stereo PCM (8 or 16 bit) mixed down to mono in place; the new length, wf made mono */
static unsigned monoMix(unsigned char *pcm, unsigned len, WAVEFORMATEX *wf)
{
    unsigned n, i;
    if (wf->wBitsPerSample == 16) {
        short *a = (short *)pcm;
        n = len / 4;
        for (i = 0; i < n; i++)
            a[i] = (short)(((int)a[2 * i] + (int)a[2 * i + 1]) / 2);
        len = n * 2;
    } else {
        n = len / 2;
        for (i = 0; i < n; i++)
            pcm[i] = (unsigned char)(((unsigned)pcm[2 * i] + (unsigned)pcm[2 * i + 1]) / 2);
        len = n;
    }
    wf->nChannels = 1;
    wf->nBlockAlign = (WORD)(wf->wBitsPerSample / 8);
    wf->nAvgBytesPerSec = wf->nSamplesPerSec * wf->nBlockAlign;
    return len;
}

static IDirectSoundBuffer *waveFill(SNDWAVE *w)
{
    char path[MAX_PATH];
    unsigned char *data, *p, *fmt = NULL, *pcm = NULL;
    unsigned size, len, pcmLen = 0;
    DSBUFFERDESC desc;
    WAVEFORMATEX wf;
    IDirectSoundBuffer *buf = NULL;
    void *a1, *a2;
    DWORD n1, n2;
    int i = wavePath(w->name, path);
    const unsigned char *ph;
    w->sig = i == 2 ? 2u : modsFileSig(path, 1) * 3u + (unsigned)i;
    w->buf[0] = NULL;
    w->ph = 0;
    memFree(w->fxPcm);
    w->fxPcm = NULL;
    w->fxCap[0] = 0;
    if (i == 2 && phOn() && (ph = phSoundData(&size)) != NULL && (data = (unsigned char *)memAlloc(size)) != NULL) {
        /* rebuild only (src\modern\placeholder.c): the file exists nowhere, the placeholder sound instead */
        memcpy(data, ph, size);
        lstrcpynA(path, "(placeholder)", sizeof(path));
        logMsg("SND: sound %s not found, placeholder used", w->name);
        w->ph = 1;
    } else if (i == 2 || !(data = (unsigned char *)tioLoadFile(path, &size))) {
        logLevel(5, "SND: %s not found\n", w->name);
        return NULL;
    }
    memset(&wf, 0, sizeof(wf));
    if (size >= 12 && !memcmp(data, "RIFF", 4) && !memcmp(data + 8, "WAVE", 4))
        for (p = data + 12; p + 8 <= data + size; p += 8 + ((len + 1) & ~1u)) {
            len = rd32(p + 4);
            if (p + 8 + len > data + size)
                len = (unsigned)(data + size - p - 8);
            if (!memcmp(p, "fmt ", 4) && len >= 16)
                fmt = p + 8;
            else if (!memcmp(p, "data", 4)) {
                pcm = p + 8;
                pcmLen = len;
            }
        }
    if (fmt && pcm && pcmLen && (fmt[0] | fmt[1] << 8) == WAVE_FORMAT_PCM) {
        wf.wFormatTag = WAVE_FORMAT_PCM;
        wf.nChannels = (WORD)(fmt[2] | fmt[3] << 8);
        wf.nSamplesPerSec = rd32(fmt + 4);
        wf.nAvgBytesPerSec = rd32(fmt + 8);
        wf.nBlockAlign = (WORD)(fmt[12] | fmt[13] << 8);
        wf.wBitsPerSample = (WORD)(fmt[14] | fmt[15] << 8);
        w->is3d = (w->flags & 0x10) && s_3dDrv && s_lis3d;
        if (w->is3d && wf.nChannels == 2 && (wf.wBitsPerSample == 8 || wf.wBitsPerSample == 16))
            pcmLen = monoMix(pcm, pcmLen, &wf);     /* (rebuild only: a 3D buffer is mono) */
        memset(&desc, 0, sizeof(desc));
        desc.dwSize = sizeof(desc);
        desc.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN | DSBCAPS_STATIC | DSBCAPS_GETCURRENTPOSITION2;
        if (w->is3d)                            /* 0x492fe0: 0x20090 (no pan control: DirectSound places it) */
            desc.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_CTRL3D | DSBCAPS_MUTE3DATMAXDISTANCE | DSBCAPS_STATIC |
                           DSBCAPS_GETCURRENTPOSITION2;
        /* (modern: always DSBCAPS_GLOBALFOCUS. Without it DirectSound mutes the buffers while the window is not in
         * front and, after Alt+Tab, sometimes did not bring them back (the user, 2026-11-15); VR needs it anyway.
         * Muting in the background is done by sndUpdate's [Sound] BackgroundSound rule instead.) */
        desc.dwFlags |= DSBCAPS_GLOBALFOCUS;
        if (w->flags & 0x20)            /* 0x492fe0 (param 6 = file flag 0x20): record flag 0x10, DSBCAPS_CTRLFX;
                                         * (the rebuild's DSBCAPS_STATIC hint off: DirectSound refuses it with
                                         * CTRLFX, E_INVALIDARG; the original's buffers never have it) */
            desc.dwFlags = (desc.dwFlags & ~(DWORD)DSBCAPS_STATIC) | DSBCAPS_CTRLFX;
        w->fxTried |= (w->flags & 0x20) != 0;
        desc.dwBufferBytes = pcmLen - pcmLen % (wf.nBlockAlign ? wf.nBlockAlign : 1);
        desc.lpwfxFormat = &wf;
        if (desc.dwBufferBytes && w->is3d && FAILED(IDirectSound8_CreateSoundBuffer(s_ds, &desc, &buf, NULL))) {
            /* (rebuild only: no 3D buffer for this file, e.g. its format: the software path) */
            DWORD fx = desc.dwFlags & DSBCAPS_CTRLFX;
            logLevel(5, "SND: %s: no 3D buffer (%u ch, %u bit), software path\n", w->name, (unsigned)wf.nChannels,
                     (unsigned)wf.wBitsPerSample);
            buf = NULL;
            w->is3d = 0;
            desc.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_CTRLPAN | DSBCAPS_GETCURRENTPOSITION2 |
                           (fx ? fx : DSBCAPS_STATIC);
        }
        if (desc.dwBufferBytes && !buf && !w->is3d && (desc.dwFlags |= DSBCAPS_GLOBALFOCUS) &&
            FAILED(IDirectSound8_CreateSoundBuffer(s_ds, &desc, &buf, NULL)))
            buf = NULL;
        if (desc.dwBufferBytes && !buf && (desc.dwFlags & DSBCAPS_CTRLFX)) {
            /* (rebuild only: no FX buffer, e.g. shorter than DirectSound's 150 ms: a plain one, without the reverb) */
            HRESULT hr;
            desc.dwFlags = (desc.dwFlags & ~(DWORD)DSBCAPS_CTRLFX) | DSBCAPS_STATIC;
            hr = IDirectSound8_CreateSoundBuffer(s_ds, &desc, &buf, NULL);
            if (FAILED(hr))
                buf = NULL;
            logLevel(5, "SND: %s: no FX buffer (%u ms), a plain one\n", w->name,
                     wf.nAvgBytesPerSec ? (unsigned)((unsigned __int64)desc.dwBufferBytes * 1000 / wf.nAvgBytesPerSec)
                                        : 0u);
        }
        w->fxCap[0] = buf && (desc.dwFlags & DSBCAPS_CTRLFX);
        w->fx[0] = NULL;
        w->fxRoom[0] = 1;
        if (buf) {
            if (SUCCEEDED(IDirectSoundBuffer_Lock(buf, 0, desc.dwBufferBytes, &a1, &n1, &a2, &n2, 0))) {
                memcpy(a1, pcm, n1);
                if (a2)
                    memcpy(a2, pcm + n1, n2);
                IDirectSoundBuffer_Unlock(buf, a1, n1, a2, n2);
                if ((w->flags & 0x20) && (w->fxPcm = (unsigned char *)memAlloc(desc.dwBufferBytes)) != NULL) {
                    memcpy(w->fxPcm, pcm, desc.dwBufferBytes);  /* (rebuild only: for the further FX buffers and
                                                                 * the Win32 build's own reverb, rvPump) */
                    w->fxBytes = desc.dwBufferBytes;
                    w->fxFlags = desc.dwFlags;
                    w->fxWf = wf;
                }
                w->bytesPerSec = wf.nAvgBytesPerSec;
                if (w->bytesPerSec)
                    w->lengthMs = (unsigned)((unsigned __int64)desc.dwBufferBytes * 1000 / w->bytesPerSec);
            } else {
                IDirectSoundBuffer_Release(buf);
                buf = NULL;
            }
        }
    }
    memFree(data);
    w->buf[0] = buf;
    if (!buf) {
        logLevel(5, "SND: %s can't be played\n", path);
        return NULL;
    }
    logLevel(6, "SND: %s loaded (%u Hz, %u bit, %u ch, %u ms)\n", path, (unsigned)wf.nSamplesPerSec,
             (unsigned)wf.wBitsPerSample, (unsigned)wf.nChannels, w->lengthMs);
    return buf;
}

/* @ 0x495b80  a sound file's record (found by name, else loaded): <SoundPath>\<name>.wav / .au, RIFF WAVE PCM.
 * flags: 8 a single buffer (SOND flag 1). Interim: see the file header (file flags 1, 0x40, 0x80, 0x100). */
static SNDWAVE *waveLoad(const char *name, unsigned flags)
{
    SNDWAVE *w;
    int i;
    for (i = 0; i < s_nWaves; i++)
        if (!_stricmp(s_waves[i].name, name)) {
            w = &s_waves[i];
            w->flags |= flags;                  /* 0x495b80: + 0x144 |= the flags */
            if (((flags & 0x10) && !w->is3d && w->buf[0] && s_3dDrv && s_lis3d && !w->ph) ||
                ((flags & 0x20) && !w->fxTried && w->buf[0])) {
                /* (rebuild only: the file was made without 3D / without FX; its buffers again, with them, when none
                 * is in use) */
                int k, busy = 0;
                for (k = 0; k < SND_BUFFERS; k++)
                    busy |= w->used[k];
                if (!busy) {
                    for (k = SND_BUFFERS - 1; k >= 0; k--) {
                        if (w->fx[k])
                            IDirectSoundFXI3DL2Reverb_Release(w->fx[k]);
                        w->fx[k] = NULL;
                        w->fxCap[k] = 0;
                        if (w->b3d[k])
                            IDirectSound3DBuffer_Release(w->b3d[k]);
                        if (w->buf[k])
                            IDirectSoundBuffer_Release(w->buf[k]);
                        w->b3d[k] = NULL;
                        w->buf[k] = NULL;
                    }
                    waveFill(w);
                }
            }
            return w->buf[0] ? w : NULL;
        }
    if (s_nWaves >= SND_WAVES) {
        logErr("SND: more than %i sound files (%s)", SND_WAVES, name);
        return NULL;
    }
    w = &s_waves[s_nWaves++];
    memset(w, 0, sizeof(*w));
    lstrcpynA(w->name, name, sizeof(w->name));
    w->flags = flags;
    return waveFill(w) ? w : NULL;
}

/* rebuild only: a further buffer of an FX file, made from its kept PCM (DirectSound's DuplicateSoundBuffer refuses
 * DSBCAPS_CTRLFX buffers) */
static HRESULT waveCopy(SNDWAVE *w, IDirectSoundBuffer **out)
{
    DSBUFFERDESC d;
    void *a1, *a2;
    DWORD n1, n2;
    HRESULT hr;
    memset(&d, 0, sizeof(d));
    d.dwSize = sizeof(d);
    d.dwFlags = w->fxFlags;
    d.dwBufferBytes = w->fxBytes;
    d.lpwfxFormat = &w->fxWf;
    *out = NULL;
    hr = IDirectSound8_CreateSoundBuffer(s_ds, &d, out, NULL);
    if (FAILED(hr))
        return hr;
    hr = IDirectSoundBuffer_Lock(*out, 0, w->fxBytes, &a1, &n1, &a2, &n2, 0);
    if (FAILED(hr)) {
        IDirectSoundBuffer_Release(*out);
        *out = NULL;
        return hr;
    }
    memcpy(a1, w->fxPcm, n1);
    if (a2)
        memcpy(a2, w->fxPcm + n1, n2);
    IDirectSoundBuffer_Unlock(*out, a1, n1, a2, n2);
    return DS_OK;
}

/* @ 0x4960e0  one of the file's buffers (the first free of 6, of 1 with file flag 8): its own or a duplicate */
static IDirectSoundBuffer *waveGetBuffer(SNDWAVE *w)
{
    int i;
    if (!s_ds || !w || !w->buf[0])
        return NULL;
    for (i = 0; i < SND_BUFFERS && (i < 1 || !(w->flags & 8)); i++) {
        if (w->used[i])
            continue;
        if (i > 0 && w->fxCap[0] && w->fxPcm) {
            /* (rebuild only: DirectSound can't duplicate an FX buffer; a new one from the kept PCM) */
            if (FAILED(dsCheck(waveCopy(w, &w->buf[i]), 10, "CreateSoundBuffer (an FX copy)"))) {
                w->buf[i] = NULL;
                logErr("Generic error in snd8Dupe() in %s", w->name);
                return NULL;
            }
            w->fxCap[i] = 1;
            w->fx[i] = NULL;
            w->fxRoom[i] = 1;
        } else if (i > 0 && FAILED(dsCheck(IDirectSound8_DuplicateSoundBuffer(s_ds, w->buf[0], &w->buf[i]), 3,
                                           "DuplicateSoundBuffer"))) {
            w->buf[i] = NULL;
            logErr("Generic error in snd8Dupe() in %s", w->name);
            return NULL;
        }
        w->used[i] = 1;
        dsCheck(IDirectSoundBuffer_SetCurrentPosition(w->buf[i], 0), 4, "SetCurrentPosition");
        snd8SetVolume(w->buf[i], 0.0f);
        if (w->is3d) {                          /* 0x4960e0 with file flag 0x10: 0x493850(b, 0, 1) DISABLE,
                                                 * 0x493c80 cone 360 / 360, 0x493d00 orientation (1, 0, 0) */
            if (!w->b3d[i] && FAILED(IDirectSoundBuffer_QueryInterface(w->buf[i], &IID_IDirectSound3DBuffer,
                                                                       (void **)&w->b3d[i])))
                w->b3d[i] = NULL;
            if (w->b3d[i]) {
                IDirectSound3DBuffer_SetMode(w->b3d[i], DS3DMODE_DISABLE, DS3D_IMMEDIATE);
                IDirectSound3DBuffer_SetConeAngles(w->b3d[i], 360, 360, DS3D_IMMEDIATE);
                IDirectSound3DBuffer_SetConeOrientation(w->b3d[i], 1.0f, 0.0f, 0.0f, DS3D_IMMEDIATE);
            }
        }
        return w->buf[i];
    }
    return NULL;
}

/* @ 0x496210  the buffer stopped and given back (a duplicate is released) */
static void waveFreeBuffer(SNDWAVE *w, IDirectSoundBuffer *b)
{
    int i;
    if (!w || !b)
        return;
    for (i = 0; i < SND_BUFFERS; i++)
        if (w->buf[i] == b && w->used[i]) {
            IDirectSoundBuffer_Stop(b);
            if (i > 0) {
                if (w->fx[i])                   /* (0x4931b0 takes the FX off only with the driver's FX switch
                                                 * 0x569084, which 0x4833e0 starts as 0; the rebuild gives its
                                                 * reference back with the buffer) */
                    IDirectSoundFXI3DL2Reverb_Release(w->fx[i]);
                w->fx[i] = NULL;
                w->fxCap[i] = 0;
                if (w->b3d[i])                  /* 0x4931b0 */
                    IDirectSound3DBuffer_Release(w->b3d[i]);
                w->b3d[i] = NULL;
                IDirectSoundBuffer_Release(b);
                w->buf[i] = NULL;
            }
            w->used[i] = 0;
            return;
        }
}

/* ---- the reverb FX (rebuilt 2026-11-17, see the file header) ---- */

/* @ 0x493db0  snd8SetFx: buffer i of the file (its record must have flag 0x10, i.e. DSBCAPS_CTRLFX) gets the I3DL2
 * reverb with the preset param[1] of the table 0x5690e0 (param = {1, preset}), or loses it (param NULL). Nothing
 * while the buffer plays (DirectSound's SetFX needs it stopped), nothing when it already has a reverb (a new preset
 * is not swapped in) or has none to take off: -1. 1 done, 0 failed. The original builds the effect list through
 * 0x493f70 (GUID_DSFX_STANDARD_I3DL2REVERB, at most 16 effects; one here), IDirectSoundBuffer8::SetFX, then
 * GetObjectInPath (IID_IDirectSoundFXI3DL2Reverb8, 0x557f34) and SetAllParameters. */
static HRESULT s_fxHr;              /* rebuild only: the last snd8SetFx's result (the log) */

static int snd8SetFx(SNDWAVE *w, int i, const int *param)
{
    IDirectSoundBuffer *b = w->buf[i];
    IDirectSoundBuffer8 *b8 = NULL;
    HRESULT hr;
    if (!w->fxCap[i] || !b)
        return 0;
    if (snd8IsPlaying(b))
        return -1;
    if (!param) {
        if (!w->fx[i])
            return -1;
    } else if (w->fx[i])
        return -1;
    else if (param[0] < 1 || param[1] < 0 || param[1] >= SND_I3DL2_PRESETS)
        return -1;                  /* (rebuild only: a preset outside the table) */
    if (FAILED(IDirectSoundBuffer_QueryInterface(b, &IID_IDirectSoundBuffer8, (void **)&b8)) || !b8)
        return 0;
    if (!param) {
        IDirectSoundFXI3DL2Reverb_Release(w->fx[i]);
        w->fx[i] = NULL;
        hr = IDirectSoundBuffer8_SetFX(b8, 0, NULL, NULL);
    } else {
        DSEFFECTDESC d;
        DWORD res = 0;
        memset(&d, 0, sizeof(d));
        d.dwSize = sizeof(d);       /* 0x493f70: size 0x20, flags 0 */
        d.guidDSFXClass = GUID_DSFX_STANDARD_I3DL2REVERB;
        hr = IDirectSoundBuffer8_SetFX(b8, 1, &d, &res);
        if (SUCCEEDED(hr))
            hr = IDirectSoundBuffer8_GetObjectInPath(b8, &GUID_DSFX_STANDARD_I3DL2REVERB, 0,
                                                     &IID_IDirectSoundFXI3DL2Reverb8, (void **)&w->fx[i]);
        if (SUCCEEDED(hr) && w->fx[i])
            hr = IDirectSoundFXI3DL2Reverb_SetAllParameters(w->fx[i],
                                                             (const DSFXI3DL2Reverb *)&g_sndI3dl2Presets[param[1]]);
        w->fxRoom[i] = g_sndI3dl2Presets[param[1]].room;
    }
    IDirectSoundBuffer8_Release(b8);
    s_fxHr = hr;
    return SUCCEEDED(hr) ? 1 : 0;
}

/* @ 0x494190  the channel's FX preset (-1: none); only a channel with the FX flag (8) takes it: +0x154, flag
 * 0x4000000 set / cleared */
void sndChannelSetFx(SNDCHAN *ch, int preset)
{
    if (!ch || !(ch->flags & SNDC_FX))
        return;
    if (preset == -1) {
        ch->fx = -1;
        ch->flags &= ~(unsigned)SNDC_FXSET;
        return;
    }
    ch->fx = preset;
    ch->flags |= SNDC_FXSET;
}

/* the channel has the FX flag (+0x04 & 8; 0x50a380 asks before 0x494190) */
int sndChannelHasFx(SNDCHAN *ch)
{
    return ch && (ch->flags & SNDC_FX) != 0;
}

/* the index of the channel's buffer among its file's, -1 */
static int chanBufIndex(SNDCHAN *ch)
{
    int i;
    if (!ch->buf || !ch->cur || !ch->cur->file)
        return -1;
    for (i = 0; i < SND_BUFFERS; i++)
        if (ch->cur->file->buf[i] == ch->buf)
            return i;
    return -1;
}

/* the failure of 0x4941d0: the record loses its FX flag, the channel its preset */
static int chanFxFailed(SNDCHAN *ch, SNDWAVE *w, int i)
{
    logErr("disable FX-effect on: %s", w->name);                               /* 0x5695c4 */
    logLevel(5, "can't set FX-effect on buffer\ndisable all effects on buffer for more safety: %s-%s\n", ch->name,
             w->name);                                                          /* 0x569570 */
    ch->flags &= ~(unsigned)SNDC_FXSET;
    w->fxCap[i] = 0;
    return 0;
}

#ifndef RCRE_PLAT_SDL
/* ---- rebuild only ([Restored] TunnelReverb, Win32 build): the own reverb when DirectSound has no I3DL2 DMO ----
 * DirectSound's effects are DMOs registered by dsdmo.dll; on a system where the I3DL2 reverb's class is not
 * registered, SetFX fails with REGDB_E_CLASSNOTREG (0x80040154; seen on Windows 11 here, 2026-11-17: chorus,
 * echo, Waves reverb are there, the I3DL2 reverb is not). The original would then log "disable FX-effect" and play
 * dry. With TunnelReverb=1 the rebuild instead feeds its own reverb (src\sound\sndmix.c smReverbProcess, the SDL
 * build's) from the FX channels' PCM: every frame, from each playing FX channel's play cursor on, its samples times
 * its volume and level (fxWet), mono, 0.1 s ahead of a looping 48 kHz stereo "return" buffer's play cursor, through
 * the reverb into that buffer. The return is a little late against the dry sound (at most a frame), which a
 * reverb's pre-delay hides. */
#include "sndmix.h"
#define RV_RATE 48000
#define RV_LEN (RV_RATE / 2)        /* the return buffer: 0.5 s, looping */
#define RV_LEAD (RV_RATE / 10)      /* written up to 0.1 s ahead of its play cursor */
#define RV_VOICES 16
static int s_fxSoft;                /* 1: SetFX failed: the own reverb */
static IDirectSoundBuffer *s_rvBuf;
static unsigned s_rvWrite;          /* the next frame of the return buffer to write */

static int rvOpen(void)
{
    DSBUFFERDESC d;
    WAVEFORMATEX wf;
    void *a1, *a2;
    DWORD n1, n2;
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = 2;
    wf.nSamplesPerSec = RV_RATE;
    wf.wBitsPerSample = 16;
    wf.nBlockAlign = 4;
    wf.nAvgBytesPerSec = RV_RATE * 4;
    memset(&d, 0, sizeof(d));
    d.dwSize = sizeof(d);
    d.dwFlags = DSBCAPS_CTRLVOLUME | DSBCAPS_GLOBALFOCUS | DSBCAPS_GETCURRENTPOSITION2;
    d.dwBufferBytes = RV_LEN * 4;
    d.lpwfxFormat = &wf;
    if (FAILED(IDirectSound8_CreateSoundBuffer(s_ds, &d, &s_rvBuf, NULL))) {
        s_rvBuf = NULL;
        return 0;
    }
    if (SUCCEEDED(IDirectSoundBuffer_Lock(s_rvBuf, 0, RV_LEN * 4, &a1, &n1, &a2, &n2, 0))) {
        memset(a1, 0, n1);
        if (a2)
            memset(a2, 0, n2);
        IDirectSoundBuffer_Unlock(s_rvBuf, a1, n1, a2, n2);
    }
    smInit(RV_RATE);
    s_rvWrite = 0;
    IDirectSoundBuffer_Play(s_rvBuf, 0, 0, DSBPLAY_LOOPING);
    logLevel(5, "SND: the own reverb's return buffer runs (48 kHz stereo, 0.5 s)\n");
    return 1;
}

/* a frame of the file's kept PCM as a mono float */
static float rvSample(const SNDWAVE *w, unsigned frame)
{
    if (w->fxWf.wBitsPerSample == 16) {
        const short *s = (const short *)w->fxPcm + (size_t)frame * w->fxWf.nChannels;
        return (w->fxWf.nChannels == 2 ? (s[0] + s[1]) * 0.5f : (float)s[0]) * (1.0f / 32768.0f);
    } else {
        const unsigned char *s = w->fxPcm + (size_t)frame * w->fxWf.nChannels;
        return ((w->fxWf.nChannels == 2 ? (s[0] + s[1]) * 0.5f : (float)s[0]) - 128.0f) * (1.0f / 128.0f);
    }
}

/* once a frame (sndUpdate): the return buffer written up to its lead */
static void rvPump(void)
{
    struct { const SNDWAVE *w; double pos, step; unsigned frames; int loop; float gain; } v[RV_VOICES];
    static float send[1024], out[2048];
    short pcm[2048];
    const SNDI3DL2 *preset = &g_sndI3dl2Presets[CARSND_TUNNEL_FX];
    DWORD play, wr;
    unsigned playF, n, ahead, off0;
    int nv = 0, i, k;
    if (!s_fxSoft || !s_ds || (!s_rvBuf && !rvOpen()))
        return;
    if (FAILED(IDirectSoundBuffer_GetCurrentPosition(s_rvBuf, &play, &wr)))
        return;
    playF = (unsigned)(play / 4) % RV_LEN;
    ahead = (s_rvWrite + RV_LEN - playF) % RV_LEN;
    if (ahead > RV_LEAD)            /* (behind the cursor after a long frame: again just ahead of it) */
        s_rvWrite = (playF + 64) % RV_LEN, ahead = 64;
    n = RV_LEAD - ahead;
    if (!n)
        return;
    off0 = ahead;                   /* the first frame to write is this many frames after the cursor */
    for (i = 0; i < SND_CHANNELS && nv < RV_VOICES; i++) {
        SNDCHAN *ch = s_chan[i];
        DWORD vp = 0;
        SNDWAVE *w;
        if (!ch || !(ch->flags & SNDC_FX) || ch->fxKeep < 0 || ch->fxWet <= 0.0f || !ch->buf || !ch->cur ||
            !(w = ch->cur->file)->fxPcm || !w->fxWf.nBlockAlign || !snd8IsPlaying(ch->buf) ||
            FAILED(IDirectSoundBuffer_GetCurrentPosition(ch->buf, &vp, NULL)))
            continue;
        v[nv].w = w;
        v[nv].frames = w->fxBytes / w->fxWf.nBlockAlign;
        v[nv].step = (double)w->fxWf.nSamplesPerSec / RV_RATE;
        v[nv].pos = (double)(vp / w->fxWf.nBlockAlign) + off0 * v[nv].step;
        v[nv].loop = (ch->cur->flags & SNDE_LOOP) != 0;
        v[nv].gain = ch->fxWet * (s_master + ch->lastVol >= 0.0f ? 1.0f :
                                  powf(10.0f, (s_master + ch->lastVol) / 20.0f));
        if (v[nv].frames)
            nv++;
        preset = &g_sndI3dl2Presets[ch->fx >= 0 && ch->fx < SND_I3DL2_PRESETS ? ch->fx : ch->fxKeep];
    }
    {   /* (the log: when the count of channels feeding it changes; with RCCARSRE_SNDDIAG its output's peak each s) */
        static int lastNv = -1;
        if (nv != lastNv)
            logLevel(5, "SND: the own reverb is fed by %i channel(s)\n", nv);
        lastNv = nv;
    }
    while (n > 0) {
        unsigned c = n > 1024 ? 1024 : n;
        void *a1, *a2;
        DWORD n1, n2;
        static float peak;
        static unsigned peakFrames;
        memset(send, 0, sizeof(float) * c);
        for (k = 0; k < nv; k++)
            for (i = 0; i < (int)c; i++) {
                double p = v[k].pos + i * v[k].step;
                unsigned f = (unsigned)p;
                if (f >= v[k].frames) {
                    if (!v[k].loop)
                        break;
                    f %= v[k].frames;
                }
                send[i] += rvSample(v[k].w, f) * v[k].gain;
            }
        for (k = 0; k < nv; k++)
            v[k].pos += c * v[k].step;
        smReverbProcess((const SMREVERB *)preset, send, out, (int)c);
        for (i = 0; i < (int)c * 2; i++) {
            float s = out[i] * 32767.0f;
            pcm[i] = (short)(s > 32767.0f ? 32767 : s < -32768.0f ? -32768 : s);
            if (fabsf(out[i]) > peak)
                peak = fabsf(out[i]);
        }
        if ((peakFrames += c) >= RV_RATE) {
            if (sndDiag())
                logLevel(5, "SNDDIAG: own reverb output peak %.4f in the last second (%i channel(s))\n", peak, nv);
            peak = 0.0f;
            peakFrames = 0;
        }
        if (SUCCEEDED(IDirectSoundBuffer_Lock(s_rvBuf, s_rvWrite * 4, c * 4, &a1, &n1, &a2, &n2, 0))) {
            memcpy(a1, pcm, n1);
            if (a2)
                memcpy(a2, (unsigned char *)pcm + n1, n2);
            IDirectSoundBuffer_Unlock(s_rvBuf, a1, n1, a2, n2);
        }
        s_rvWrite = (s_rvWrite + c) % RV_LEN;
        n -= c;
    }
}

static void rvClose(void)
{
    if (s_rvBuf) {
        IDirectSoundBuffer_Stop(s_rvBuf);
        IDirectSoundBuffer_Release(s_rvBuf);
    }
    s_rvBuf = NULL;
}
#define FX_SOFT s_fxSoft
#else
#define FX_SOFT 0
#endif

/* rebuild only ([Restored] TunnelReverb, src\modern\modern.c): the reverb of the kept preset put on the buffer
 * whenever it is stopped (whether the car is in a tunnel or not; SetFX can't while it plays), its level lRoom =
 * the preset's + 20 log10(the channel's fxWet), -100 dB at 0; set again when it moved by 0.5 dB or reached an end.
 * Win32: when SetFX fails (no I3DL2 DMO, see above), the own reverb instead (rvPump). */
static int chanFxFade(SNDCHAN *ch, SNDWAVE *w, int i)
{
    int param[2];
    SNDI3DL2 p;
    LONG room;
    if (FX_SOFT)
        return 1;
    param[0] = 1;
    param[1] = ch->fx >= 0 && ch->fx < SND_I3DL2_PRESETS ? ch->fx : ch->fxKeep;
    if (!w->fx[i]) {
        int r = snd8SetFx(w, i, param);
#ifndef RCRE_PLAT_SDL
        if (r == 0) {               /* (no I3DL2 DMO: the own reverb from now on) */
            s_fxSoft = 1;
            logMsg("SND: DirectSound's I3DL2 reverb can't be set on %s (0x%08x): the rebuild's own reverb instead",
                   w->name, (unsigned)s_fxHr);
            return 1;
        }
#endif
        if (r == 0)
            return chanFxFailed(ch, w, i);
        if (r == 1) {
            logLevel(5, "SND: reverb (I3DL2 preset 0x%x) on %s / %s, level %.2f\n", param[1], ch->name, w->name,
                     (double)ch->fxWet);
            w->fxRoom[i] = 1;       /* (its level set below) */
        }
        if (!w->fx[i])
            return 1;               /* (playing: at its next stop) */
    }
    p = g_sndI3dl2Presets[param[1]];
    room = ch->fxWet <= 0.0001f ? -10000 : (LONG)(p.room + 2000.0 * log10((double)ch->fxWet));
    if (room < -10000)
        room = -10000;
    if (room == w->fxRoom[i] ||
        (labs(room - w->fxRoom[i]) < 50 && room != -10000 && room != p.room && w->fxRoom[i] != 1))
        return 1;
    p.room = (int)room;
    if (FAILED(IDirectSoundFXI3DL2Reverb_SetAllParameters(w->fx[i], (const DSFXI3DL2Reverb *)&p)))
        return chanFxFailed(ch, w, i);
    w->fxRoom[i] = room;
    return 1;
}

/* @ 0x4941d0  the channel's FX on its buffer: a record with flag 0x10 gets the channel's preset while flag 0x4000000
 * is set, else loses it (0x493db0; "swap FX" logged when it changed); a failure takes the flag off the record and
 * the request off the channel */
static int chanFx(SNDCHAN *ch)
{
    SNDWAVE *w;
    int i = chanBufIndex(ch), r, param[2];
    if (i < 0 || !(w = ch->cur->file)->fxCap[i])
        return 1;
    if (sfxSpaces())                /* (rebuild only: SoundSpaces has the tunnel in its own room, sndfx.c) */
        return 1;
    if (g_modern.tunnelReverb && ch->fxKeep >= 0)
        return chanFxFade(ch, w, i);
    if (ch->flags & SNDC_FXSET) {
        param[0] = 1;
        param[1] = ch->fx;
        r = snd8SetFx(w, i, param);
    } else
        r = snd8SetFx(w, i, NULL);
    if (r == 0)
        return chanFxFailed(ch, w, i);
    if (r != -1)
        logLevel(5, "swap FX: %s-%s\n", ch->name, w->name);                   /* 0x569560 */
    return 1;
}

/* rebuild only ([Restored] TunnelReverb): the level follows the request, 0.5 s from 0 to 1 and back */
static void chanFxWet(SNDCHAN *ch, unsigned ms)
{
    float target = (ch->flags & SNDC_FXSET) ? 1.0f : 0.0f, was = ch->fxWet;
    if (ch->fxKeep < 0 || !g_modern.tunnelReverb || was == target)
        return;
    ch->fxWet = was < target ? (was + ms / 500.0f > target ? target : was + ms / 500.0f)
                             : (was - ms / 500.0f < target ? target : was - ms / 500.0f);
    if (ch->fxWet == target)
        logLevel(5, "SND: reverb on %s faded %s\n", ch->name, target > 0.0f ? "in" : "out");
}

/* ---- the channels ---- */

/* @ 0x495a40 */
SNDENTRY *sndChannelSound(SNDCHAN *ch, int index)
{
    return ch && index >= 0 && index < ch->n ? &ch->e[index] : NULL;
}

/* +0x124 */
int sndChannelCount(SNDCHAN *ch)
{
    return ch ? ch->n : 0;
}

/* +0x148 the current sound's clock, ms */
unsigned sndChannelElapsed(SNDCHAN *ch)
{
    return ch ? ch->elapsed : 0;
}

/* +0x48 the channel's volume, dB */
void sndChannelSetVolume(SNDCHAN *ch, float dB)
{
    if (ch)
        ch->volume = dB;
}

const char *sndChannelName(SNDCHAN *ch)
{
    return ch ? ch->name : "";
}

/* +0x00 the channel's kind: 1 a point with a cone, 2 a point, 3 a volume */
int sndChannelKind(SNDCHAN *ch)
{
    return ch ? ch->kind : 0;
}

/* +0x50 / +0x158 the maximum distance and the last distance to the listener (rebuild only, for the log) */
float sndChannelMaxDist(SNDCHAN *ch)
{
    return ch ? ch->maxDist : 0.0f;
}

float sndChannelDist(SNDCHAN *ch)
{
    return ch ? ch->dist : 0.0f;
}

/* the channel has a buffer, i.e. it is heard now (+0x134; rebuild only, for the log) */
int sndChannelHeard(SNDCHAN *ch)
{
    return ch && ch->cur && ch->buf != NULL;
}

/* +0x100 the position (rebuild only, for the log) */
const float *sndChannelPos(SNDCHAN *ch)
{
    return ch->pos;
}

/* @ 0x483d60 (the channel's part)  an object channel's node (+0x160; +0x164 is set to -1 there) */
void sndChannelSetBone(SNDCHAN *ch, void *node)
{
    if (ch)
        ch->bone = node;
}

/* @ 0x495950  the driver runs (0x14823a8) */
int sndRunning(void)
{
    return s_ds != NULL;
}

/* the name of the channel's sound file (rebuild only, for the log) */
const char *sndChannelSoundName(SNDCHAN *ch, int index)
{
    SNDENTRY *e = sndChannelSound(ch, index);
    return e && e->file ? e->file->name : "-";
}

/* @ 0x4947b0  the position, the velocity (NULL: none) and the cone's direction (NULL: 0, 0, 1) */
void sndChannelSetPos(SNDCHAN *ch, const float *pos, const float *vel, const float *dir)
{
    static const float zero[3] = {0.0f, 0.0f, 0.0f}, fwd[3] = {0.0f, 0.0f, 1.0f};   /* 0x70c998, 0x55e9b0 */
    if (!s_ds || !ch)
        return;
    memcpy(ch->pos, pos, sizeof(ch->pos));
    memcpy(ch->vel, vel ? vel : zero, sizeof(ch->vel));
    memcpy(ch->dir, dir ? dir : fwd, sizeof(ch->dir));
}

/* the 3D interface of the channel's buffer (+0x134's record + 0x48), NULL without one */
static IDirectSound3DBuffer *chan3d(SNDCHAN *ch)
{
    int i;
    if (!ch->buf || !ch->cur || !ch->cur->file)
        return NULL;
    for (i = 0; i < SND_BUFFERS; i++)
        if (ch->cur->file->buf[i] == ch->buf)
            return ch->cur->file->b3d[i];
    return NULL;
}

/* @ 0x494860  the channel's buffer: acquired when wanted (0 if there is none free), given back when not */
static int chanBuffer(SNDCHAN *ch, int want)
{
    if (!want) {
        if (ch->buf) {
            waveFreeBuffer(ch->cur->file, ch->buf);
            ch->buf = NULL;
        }
    } else if (!ch->buf) {
        ch->buf = waveGetBuffer(ch->cur->file);
        if (!ch->buf)
            return 0;
        ch->att = 0.0f;
        ch->pan = 0.0f;
        ch->lastVol = -1000.0f;
        if (sfxOn())
            sfxChannel(ch, voiceOf(ch->buf), 1);    /* (rebuild only: the [Sound] keys) */
        if (ch->cur->flags & SNDE_DS3D) {       /* 0x494980: mode NORMAL, the distances (0x493ba0; the cone of kind 1
                                                 * is not rebuilt) */
            IDirectSound3DBuffer *b = chan3d(ch);
            if (b) {
                IDirectSound3DBuffer_SetMode(b, DS3DMODE_NORMAL, DS3D_IMMEDIATE);
                if (ch->minDist <= ch->maxDist && ch->minDist >= 0.0f) {
                    if (fabsf(ch->minDist) >= 1e-6f)
                        IDirectSound3DBuffer_SetMinDistance(b, ch->minDist, DS3D_IMMEDIATE);
                    IDirectSound3DBuffer_SetMaxDistance(b, ch->maxDist, DS3D_IMMEDIATE);
                }
            }
        }
    }
    return 1;
}

/* @ 0x494720  the channel silent at once */
void sndChannelStopNow(SNDCHAN *ch)
{
    if (!ch)
        return;
    if (ch->cur)
        chanBuffer(ch, 0);
    ch->buf = NULL;
    ch->cur = NULL;
    ch->curIndex = -1;
}

/* @ 0x4949f0  the clock moved on by ms: 0 when the sound is over; else the byte position in the file, *run 0
 * inside a loop's pause */
static int chanTime(SNDCHAN *ch, unsigned ms, int *run)
{
    unsigned t = ch->elapsed + ms, period, len = ch->cur->file->lengthMs;
    ch->elapsed = t;
    if (ch->end < t) {
        *run = 0;
        return 0;
    }
    period = len + ch->pause;
    if (period == 0)
        return 0;
    t %= period;
    if (t < ch->pause) {
        *run = 0;
        t = 0;
    } else {
        *run = 1;
        t -= ch->pause;
        if (len < t) {
            *run = 0;
            t = len;
        }
    }
    ch->bytePos = ch->cur->file->bytesPerSec * t / 1000;        /* (32 bit, as the original) */
    return 1;
}

/* @ 0x494ac0  the channel can be heard: 2D sounds always; a point within its maximum distance of the nearest
 * listener; a volume (kind 3) by the main listener's distance to its prism (0x412970: 0 inside), which also moves
 * the channel's position to the prism's nearest point; a DS3D sound (entry flag 4) within its maximum distance of
 * the main listener. */
static int chanAudible(SNDCHAN *ch)
{
    int i;
    if (ch->cur->flags & SNDE_2D) {
        ch->dist = 0.0f;
        return 1;
    }
    if (ch->cur->flags & SNDE_DS3D) {           /* the main listener's distance */
        float x = ch->pos[0] - s_lisPos[s_listener][0], y = ch->pos[1] - s_lisPos[s_listener][1],
              z = ch->pos[2] - s_lisPos[s_listener][2];
        ch->dist = (float)sqrt(x * x + y * y + z * z);
        return ch->dist <= ch->maxDist;
    }
    if (ch->kind < 1)
        return 0;
    if (ch->kind > 2) {
        if (ch->kind != 3)
            return 0;
        if (prismNearest(s_lisPos[s_listener], &ch->prism, ch->pos, &ch->dist, NULL) == 2)
            ch->dist = 0.0f;
        return ch->dist <= ch->maxDist;
    }
    ch->dist = 2e6f;
    for (i = 0; i < s_nListeners; i++) {
        float x = ch->pos[0] - s_lisPos[i][0], y = ch->pos[1] - s_lisPos[i][1], z = ch->pos[2] - s_lisPos[i][2];
        float d = (float)sqrt(x * x + y * y + z * z);
        if (d <= ch->dist)
            ch->dist = d;
    }
    return ch->dist <= ch->maxDist;
}

/* @ 0x494c70  a DS3D sound within its maximum distance: the buffer's position and velocity, deferred (the cone's
 * orientation of kind 1 is not rebuilt) */
static void chan3DPlace(SNDCHAN *ch)
{
    IDirectSound3DBuffer *b;
    if ((ch->cur->flags & (SNDE_2D | SNDE_DS3D)) != SNDE_DS3D || !(ch->dist <= ch->maxDist) || !(b = chan3d(ch)))
        return;
    IDirectSound3DBuffer_SetPosition(b, ch->pos[0], ch->pos[1], ch->pos[2], DS3D_DEFERRED);
    IDirectSound3DBuffer_SetVelocity(b, ch->vel[0], ch->vel[1], ch->vel[2], DS3D_DEFERRED);
}

/* @ 0x494ce0  the software path of a point sound (entry flags 2 and 4 clear): no attenuation up to the minimum
 * distance, then linearly to -20 dB at the maximum; with one listener the pan is -attenuation times the cosine
 * between the listener's x axis and the direction to the source */
static void chanSoftPan(SNDCHAN *ch)
{
    if (ch->cur->flags & (SNDE_2D | SNDE_DS3D))
        return;
    if (ch->minDist < ch->dist) {
        if (ch->dist < ch->maxDist) {
            float d = ch->dist, lo = ch->minDist, f;
            if (lo <= d) {
                if (d <= ch->maxDist) {
                    f = ch->maxDist - lo;
                    f = fabsf(f) >= 1e-6f ? (d - lo) * -1.0f / f : 0.0f;
                } else
                    f = -1.0f;
            } else
                f = 0.0f;
            ch->att = f * 20.0f;
            if (s_nListeners < 2) {
                ch->dir[0] = ch->pos[0] - s_lisPos[s_listener][0];
                ch->dir[1] = ch->pos[1] - s_lisPos[s_listener][1];
                ch->dir[2] = ch->pos[2] - s_lisPos[s_listener][2];
                ch->pan = (float)(-(double)ch->att * vecCosAngle(s_lisAxis[s_listener], ch->dir));
            } else
                ch->pan = 0.0f;
        }
    } else {
        ch->att = 0.0f;
        ch->pan = 0.0f;
    }
    snd8SetPan(ch->buf, ch->pan);
}

/* @ 0x494e50  the volume: the sound's + the distance's + the channel's, in the first fade-in ms rising linearly
 * from -20 dB, in the last fade-out ms falling to -20 dB; set with the master when it changed */
static int s_ambientMuted;          /* rebuild only (modern Lua rc.levelAmbient(false)) */

static void chanVolume(SNDCHAN *ch)
{
    SNDENTRY *e = ch->cur;
    float v = e->volume + ch->att + ch->volume, t, len;
    if (ch->ambient && s_ambientMuted && (e->flags & SNDE_LOOP))    /* (modern: the level's looping ambience muted
                                                                     * by a game mode's script; one-shots, e.g. a
                                                                     * prop's hit, never) */
        v = -100.0f;
    unsigned ms = (unsigned)e->fadeIn;
    if (ms != 0 && ch->elapsed <= ch->pause + ms) {
        t = (float)(ch->elapsed - ch->pause);
        len = (float)ms;
        if (t < 0.0f)
            v = -20.0f;
        else if (t <= len)
            v = fabsf(len) >= 1e-6f ? (v - -20.0f) * t / len - 20.0f : 0.0f;
    }
    ms = (unsigned)e->fadeOut;
    if (ms != 0 && ch->end <= ms + ch->elapsed) {
        t = (float)(ch->end - ch->elapsed);
        len = (float)ms;
        if (t < 0.0f)
            v = -20.0f;
        else if (t <= len)
            v = fabsf(len) >= 1e-6f ? (v - -20.0f) * t / len - 20.0f : 0.0f;
    }
    if (v != ch->lastVol) {
        ch->lastVol = v;
        snd8SetVolume(ch->buf, s_master + v);
    }
}

/* @ 0x4948f0  the buffer runs from the clock's position (looping by entry flag 8), or stops (also while the
 * effects are paused, unless the channel plays in pause, and when the channel is muted) */
static void chanRun(SNDCHAN *ch, int run)
{
    int playing;
    if ((s_paused && !(ch->flags & SNDC_INPAUSE)) || (ch->flags & SNDC_MUTED))
        run = 0;
    if (!ch->buf)
        return;
    playing = snd8IsPlaying(ch->buf);
    if (!run) {
        if (playing)
            dsCheck(IDirectSoundBuffer_Stop(ch->buf), 5, "Stop");
    } else if (!playing && !(ch->cur->file->ph && ch->cur->file->phLooped)) {   /* (rebuild only: placeholder.c) */
        HRESULT hr;
        dsCheck(IDirectSoundBuffer_SetCurrentPosition(ch->buf, ch->bytePos), 4, "SetCurrentPosition");
        hr = dsCheck(IDirectSoundBuffer_Play(ch->buf, 0, 0, (ch->cur->flags & SNDE_LOOP) && !ch->cur->file->ph
                                                                ? DSBPLAY_LOOPING : 0), 6, "Play");
        /* (rebuild only, placeholder.c: a continuous sound's placeholder was heard once: a looping entry, a loop
         * count, or one the game enters at an offset it writes (the engine's revs, carsnd.c)) */
        if (ch->cur->file->ph && ((ch->cur->flags & SNDE_LOOP) || ch->cur->loops > 1 || ch->cur->start > 0))
            ch->cur->file->phLooped = 1;
        if (sndDiag()) {
            LONG vol = 1, pan = 1;
            IDirectSoundBuffer_GetVolume(ch->buf, &vol);
            IDirectSoundBuffer_GetPan(ch->buf, &pan);
            logLevel(5, "SNDDIAG: start %s / %s at byte %u, clock %u of %u ms, volume %i pan %i (1/100 dB), hr 0x%08x"
                     " (sound %i flags 0x%x loops %i)%s\n", ch->name, ch->cur->file->name, ch->bytePos, ch->elapsed,
                     ch->end, (int)vol, (int)pan, (unsigned)hr, ch->curIndex, ch->cur->flags, ch->cur->loops,
                     ch->cur->file->ph ? " placeholder" : "");
        }
    }
}

/* rebuild only (modern PadSpeaker, src\modern\padspk.c): a player's car has hit what this channel sounds for */
void sndChannelTap(SNDCHAN *ch, int index, int player, float k, int ms)
{
    DWORD now = platTicksMs();
    if (!ch || player < 0 || player > 1)
        return;
    if (!ch->tap[player].ms || ch->tap[player].index != index || now - ch->tap[player].at > ch->tap[player].ms ||
        k > ch->tap[player].k)
        ch->tap[player].k = k;
    ch->tap[player].index = index;
    ch->tap[player].at = now;
    ch->tap[player].ms = (DWORD)ms;
}

/* .. and it has just started a sound that is heard */
static void chanTapped(SNDCHAN *ch)
{
    DWORD now = platTicksMs();
    int p;
    for (p = 0; p < 2; p++) {
        if (!ch->tap[p].ms || ch->tap[p].index != ch->curIndex)
            continue;
        if (now - ch->tap[p].at <= ch->tap[p].ms) {
            int vary = sfxOn();
            padSpeakerHit(p, ch, ch->curIndex, ch->tap[p].k, ch->cur->volume + ch->volume, vary ? ch->sx.vPitch : 1.0f,
                          vary ? ch->sx.vGain : 1.0f, vary ? ch->sx.vCut : 0.0f);
        }
        ch->tap[p].ms = 0;
    }
}

/* @ 0x4944e0  the channel plays its sound index (-1 or none: it stops), by the sound's flags: not over another
 * sound (0x20), not from silence (0x10), no restart (0x80), queued behind the current pass (0x40), after the
 * current sound's fade-out unless it cuts (0x200) */
int sndChannelPlay(SNDCHAN *ch, int index)
{
    SNDENTRY *e = NULL, *cur;
    int run, a;
    if (!s_ds || !ch)
        return 0;
    if (!s_on) {                                /* (interim, see the file header) */
        sndChannelStopNow(ch);
        return 1;
    }
    if (index >= 0 && index < ch->n) {
        e = &ch->e[index];
        if (e->file && e->file->ph) {
            /* rebuild only (src\modern\placeholder.c): the placeholder of a file that exists nowhere is not
             * repeated endlessly: a continuous sound's (chanRun: looping, a loop count, entered at an offset) plays
             * once and the file stays silent; any other is ignored while its channel keeps asking for one within
             * 3 s of the last request (the engine's re-triggered recording), so a menu click plays it every time */
            DWORD now = platTicksMs();
            int quiet = !ch->phLast || now - ch->phLast >= 3000;
            ch->phLast = now ? now : 1;
            if (e->file->phLooped || !quiet)
                return 1;
        }
        cur = ch->cur;
        if (cur) {
            if (e->flags & SNDE_NOT_OVER)
                return 1;
        } else if (e->flags & SNDE_NOT_FROM_SILENCE)
            return 1;
        if (cur == e && (e->flags & SNDE_NO_RESTART))
            return 1;
    }
    cur = ch->cur;
    if (cur) {
        if (e && (e->flags & SNDE_QUEUED)) {
            unsigned t = cur->file->lengthMs;
            ch->pending = index;
            ch->end = t;
            if (cur->file->bytesPerSec)
                t = ch->bytePos * 1000 / cur->file->bytesPerSec;
            ch->elapsed = t;
            return 1;
        }
        if (!(e && (e->flags & SNDE_CUT)) && cur->fadeOut != 0) {
            if (cur->fadeOut < (int)(ch->end - ch->elapsed)) {
                if (cur->file->bytesPerSec == 0)
                    ch->elapsed = ch->end;
                else
                    ch->elapsed = ch->bytePos * 1000 / cur->file->bytesPerSec;
                ch->end = ch->elapsed + (unsigned)cur->fadeOut;
            }
            ch->pending = index;
            return 1;
        }
        sndChannelStopNow(ch);
    }
    if (e && e->file) {
        ch->pending = e->next;
        ch->pause = (unsigned)e->pause;
        ch->cur = e;
        ch->curIndex = index;
        ch->end = e->file->lengthMs + ch->pause;
        if (e->loops == 0) {
            if ((e->flags & SNDE_LOOP) && !e->file->ph)     /* (rebuild only: the placeholder, one pass) */
                ch->end = 0x7fffffff;
        } else if (!e->file->ph)
            ch->end *= (unsigned)e->loops;
        ch->bytePos = 0;
        ch->elapsed = (unsigned)e->start;
        if (sfxOn())
            sfxBegin(ch);                       /* (rebuild only: SoundVariety's draw for this start) */
        a = chanAudible(ch);
        if (a) {
            if (chanBuffer(ch, a)) {
                if (!chanTime(ch, 0, &run))
                    return 0;
                /* 0x494c70 the DS3D position (interim: none) */
                chanSoftPan(ch);
                chanFx(ch);             /* 0x4941d0 */
                chanVolume(ch);
                chanRun(ch, run != 0);
                if (ch->tap[0].ms || ch->tap[1].ms)
                    chanTapped(ch);
                return 1;
            }
            sndChannelStopNow(ch);
        }
    }
    return 1;
}

/* @ 0x494750 */
int sndChannelPlaying(SNDCHAN *ch)
{
    return ch && ch->cur != NULL;
}

/* @ 0x494770  the channel's current sound is index */
int sndChannelIsPlaying(SNDCHAN *ch, int index)
{
    return ch && index >= 0 && index < ch->n && ch->cur == &ch->e[index];
}

/* the channel's sound index playing (+0x12c), -1 */
int sndChannelCurrent(SNDCHAN *ch)
{
    return ch && ch->cur ? ch->curIndex : -1;
}

typedef struct NEXTFIND {
    const char *name;               /* 0x14929a4 the SOND whose following sound is looked for (its +0xa0) */
    int index;                      /* 0x14929a8 */
    SNDENTRY *e;
} NEXTFIND;

/* @ 0x495870  the SOND siblings counted: the one with the name is the entry's following sound */
static int findNext(MODOBJ *o, int msg, void *param)
{
    NEXTFIND *f = (NEXTFIND *)param;
    (void)msg;
    if (o->cls != MOD_SOND)
        return 1;
    if (!strcmp(o->name, f->name))
        f->e->next = f->index;
    f->index++;
    return 1;
}

/* @ 0x4956d0  each SOND child: the channel's next sound entry (flags, loops, pause, fades), its file loaded */
/* rebuild only (modern added cars, Lua API 1.7): while set, a channel being made asks it for the file a sound is
 * played from instead of its own (NULL / "" / a file that is nowhere: its own) */
static const char *(*s_nameMap)(const char *name, void *ctx);
static void *s_nameMapCtx;

void sndChannelNameMap(const char *(*map)(const char *name, void *ctx), void *ctx)
{
    s_nameMap = map;
    s_nameMapCtx = ctx;
}

static const char *mappedName(const char *name)
{
    const char *alt = s_nameMap ? s_nameMap(name, s_nameMapCtx) : NULL;
    char path[MAX_PATH];
    if (!alt || !alt[0])
        return name;
    if (wavePath(alt, path) == 2) {
        logLevel(2, "SND: no sound file %s (wav / au) for %s, the game's own is played\n", alt, name);
        return name;
    }
    logLevel(5, "SND: %s is played from %s (an added car's sound)\n", name, alt);
    return alt;
}

static int addSound(MODOBJ *o, int msg, void *param)
{
    SNDCHAN *ch = (SNDCHAN *)param;
    const MODSOND *s = (const MODSOND *)o;
    unsigned of = o->flags10, fileFlags;
    SNDENTRY *e;
    NEXTFIND f;
    (void)msg;
    if (o->cls != MOD_SOND)
        return 1;
    if (ch->curIndex >= ch->n)                  /* (0x14929ac, the entry being filled, kept here while creating) */
        return 0;
    e = &ch->e[ch->curIndex];
    e->flags = 0;
    e->loops = s->loops;
    e->pause = s->pause;
    e->volume = 0.0f;
    e->fadeIn = s->fadeIn;
    e->fadeOut = s->fadeOut;
    if (of & 0x20)
        e->flags = SNDE_LOOP;
    if (of & 0x100)
        e->flags |= SNDE_NOT_OVER;
    if (of & 0x400)
        e->flags |= SNDE_NO_RESTART;
    if (of & 0x4000)
        e->flags |= SNDE_NOT_FROM_SILENCE;
    if (of & 0x800)
        e->flags |= SNDE_QUEUED;
    if (of & 0x200)
        e->flags |= 0x100;
    if (of & 0x10000)
        e->flags |= SNDE_CUT;
    if ((of & 8) || (ch->flags & SNDC_2D))
        e->flags |= SNDE_2D;
    else if (s_3d && (ch->kind == 1 || ch->kind == 2))  /* 0x49579d: the 3D switch (0x495990), a point channel */
        e->flags |= SNDE_DS3D;
    e->next = -1;
    fileFlags = (of & 1) ? 10 : 2;
    if (e->flags & SNDE_DS3D)                   /* 0x4957db */
        fileFlags |= 0x10;
    if (ch->flags & SNDC_FX)
        fileFlags |= 0x20;
    if (ch->flags & SNDC_OWNFILES)
        fileFlags |= 1;
    if (of & 0x20000)
        fileFlags |= 0x40;
    if (of & 0x40000)
        fileFlags |= 0x80;
    if (of & 0x80000)
        fileFlags |= 0x100;
    e->file = waveLoad(mappedName(o->name), fileFlags);
    if (!e->file)
        return 0;
    f.name = s->next;
    f.index = 0;
    f.e = e;
    modForAllChild(o->parent, findNext, &f);
    ch->curIndex++;
    return 1;
}

/* @ 0x4959a0 (with the common part of 0x495340 / 0x495480)  a free channel with room for n sounds */
static SNDCHAN *chanAlloc(int n)
{
    SNDCHAN *ch;
    int slot;
    for (slot = 0; slot < SND_CHANNELS && s_chan[slot]; slot++)
        ;
    if (slot == SND_CHANNELS)
        return NULL;
    if (!(ch = (SNDCHAN *)memCalloc(1, sizeof(SNDCHAN))))
        return NULL;
    if (n > 0 && !(ch->e = (SNDENTRY *)memCalloc((size_t)n, sizeof(SNDENTRY)))) {
        memFree(ch);
        return NULL;
    }
    ch->n = n;
    ch->flags = SNDC_USED;
    ch->curIndex = -1;                          /* +0x12c */
    ch->fx = -1;                                /* +0x154 */
    ch->fxKeep = -1;
    ch->slot = slot;
    s_chan[slot] = ch;
    return ch;
}

/* @ 0x495420 -> 0x495340  a point channel (the cone angle is 360: kind 2) with its minimum and maximum distance */
static SNDCHAN *chanPoint(int n, float minDist, float maxDist)
{
    SNDCHAN *ch = chanAlloc(n);
    if (!ch)
        return NULL;
    ch->kind = 2;
    ch->minDist = minDist;
    ch->maxDist = maxDist;
    ch->dir[2] = 1.0f;                          /* 0x55e9b0 */
    ch->pos[1] = 2e6f;                          /* +0x104 */
    return ch;
}

/* @ 0x495480  a volume channel (kind 3): the prism copied (0x2b dwords) */
static SNDCHAN *chanVolumeKind(int n, const PRISM *prism, float minDist, float maxDist)
{
    SNDCHAN *ch = chanAlloc(n);
    if (!ch)
        return NULL;
    ch->kind = 3;
    ch->minDist = minDist;
    ch->maxDist = maxDist;
    memcpy(&ch->prism, prism, sizeof(ch->prism));
    return ch;
}

/* @ 0x4954e0  a channel of an SNCH object, by its parent: an EVOL of type 2 (a prism) makes a volume channel, an
 * EVOL of type 4 (a sphere) a point at the sphere's centre whose maximum distance is the sphere's radius (written
 * into the SNCH too), any other EVOL none; a MESH with flag 0x20 a volume channel of the mesh's prism (+0x14c),
 * a MESH without it none; otherwise 2D with SNCH flag 4 (0x495450: a point of 0 / 10 with channel flag 2), else a
 * point with the SNCH's minimum and maximum distance (0x495420). Then the flags, the distances, the name and the
 * sounds; sound 0 starts at once with SNCH flag 2. */
static SNDCHAN *channelCreate(MODOBJ *snch, unsigned extraFlags, int fxKeep);

SNDCHAN *sndChannelCreate(MODOBJ *snch)
{
    return channelCreate(snch, 0, -1);
}

/* rebuild only ([Restored] TunnelReverb, src\game\carsnd.c): 0x4954e0 as if the SNCH had flag 0x10 (channel flag
 * 8: its files load with file flag 0x20, their buffers with DSBCAPS_CTRLFX); the reverb of preset stays on its
 * buffers and fades with the requests (chanFxFade) */
SNDCHAN *sndChannelCreateFx(MODOBJ *snch, int preset)
{
    return channelCreate(snch, 0x10, preset >= 0 && preset < SND_I3DL2_PRESETS ? preset : -1);
}

static SNDCHAN *channelCreate(MODOBJ *snch, unsigned extraFlags, int fxKeep)
{
    MODSNCH *s = (MODSNCH *)snch;
    MODOBJ *par;
    SNDCHAN *ch;
    unsigned of;
    int n;
    if (!s_ds || !snch)
        return NULL;
    n = modGetNObjects(snch, MOD_SOND);
    par = snch->parent;
    if (par && par->cls == MOD_EVOL) {
        MODEVOL *v = (MODEVOL *)par;
        if (v->type == 2) {
            ch = chanVolumeKind(n, (const PRISM *)v->shape, s->minDist, s->maxDist);
        } else if (v->type == 4) {
            s->maxDist = v->shape[3];
            ch = chanPoint(n, s->minDist, s->maxDist);
            if (!ch)
                return NULL;
            sndChannelSetPos(ch, v->shape, NULL, NULL);
        } else
            return NULL;
    } else if (par && par->cls == MOD_MESH) {
        if (!(par->flags10 & 0x20))
            return NULL;
        ch = chanVolumeKind(n, (const PRISM *)&((MODMESH *)par)->nPrism, s->minDist, s->maxDist);
    } else if (snch->flags10 & 4) {
        ch = chanPoint(n, 0.0f, 10.0f);
    } else
        ch = chanPoint(n, s->minDist, s->maxDist);
    if (!ch)
        return NULL;
    of = snch->flags10 | extraFlags;
    if (of & 2)
        ch->flags |= SNDC_AUTOPLAY;
    if (of & 4)
        ch->flags |= SNDC_2D;
    if (of & 8)
        ch->flags |= SNDC_INPAUSE;
    if (of & 0x10)
        ch->flags |= SNDC_FX;
    if (of & 0x20)
        ch->flags |= SNDC_OWNFILES;
    ch->fxKeep = fxKeep;
    ch->minDist = s->minDist;
    ch->maxDist = s->maxDist;
    ch->volume = 0.0f;
    ch->pending = -1;
    lstrcpynA(ch->name, snch->name, sizeof(ch->name));
    sfxSrcInit(&ch->sx);
    ch->curIndex = 0;
    modForAllChild(snch, addSound, ch);
    ch->curIndex = -1;
    if ((ch->flags & SNDC_AUTOPLAY) && ch->n > 0)
        sndChannelPlay(ch, 0);
    return ch;
}

/* @ 0x495270 */
void sndChannelDestroy(SNDCHAN *ch)
{
    if (!ch)
        return;
    sndChannelStopNow(ch);
    if (ch->slot >= 0 && ch->slot < SND_CHANNELS && s_chan[ch->slot] == ch)
        s_chan[ch->slot] = NULL;
    memFree(ch->e);
    memFree(ch);
}

/* @ 0x4944a0  every channel silent */
void sndStopAll(void)
{
    int i;
    if (!s_ds)
        return;
    for (i = 0; i < SND_CHANNELS; i++)
        if (s_chan[i])
            sndChannelStopNow(s_chan[i]);
}

/* @ 0x4944d0 */
static void oneShotsPause(int on);

void sndPause(int on)
{
    s_paused = on;
    oneShotsPause(on);                          /* (rebuild only: the scripts' sounds) */
}

/* @ 0x495980 / 0x495990  the 3D switch: the channels made from now on give their point sounds DS3D buffers */
void sndSet3D(int on)
{
    if (on != s_3d)
        logLevel(5, "SND: 3D %s\n", on ? "on" : "off (the software path)");
    s_3d = on != 0;
}

int sndGet3D(void)
{
    return s_3d;
}

/* @ 0x495090 -> 0x4938b0  the DS3D listener at the main camera (NULL: the origin, looking along z): its place, front
 * = the matrix's -z row, top = its y row, no velocity; the factors kept (GetAllParameters / SetAllParameters,
 * deferred) */
static void listener3D(const float *cam)
{
    DS3DLISTENER l;
    if (!s_lis3d)
        return;
    memset(&l, 0, sizeof(l));
    l.dwSize = sizeof(l);
    if (FAILED(IDirectSound3DListener_GetAllParameters(s_lis3d, &l)))
        return;
    if (cam) {
        l.vPosition.x = s_lisPos[s_listener][0], l.vPosition.y = s_lisPos[s_listener][1];
        l.vPosition.z = s_lisPos[s_listener][2];
        l.vOrientFront.x = -cam[8], l.vOrientFront.y = -cam[9], l.vOrientFront.z = -cam[10];
        l.vOrientTop.x = cam[4], l.vOrientTop.y = cam[5], l.vOrientTop.z = cam[6];
    } else {
        l.vPosition.x = l.vPosition.y = l.vPosition.z = 0.0f;
        l.vOrientFront.x = 0.0f, l.vOrientFront.y = 0.0f, l.vOrientFront.z = -1.0f;    /* (0x55e9b0 negated) */
        l.vOrientTop.x = 0.0f, l.vOrientTop.y = 1.0f, l.vOrientTop.z = 0.0f;           /* 0x55e9a0 */
    }
    if (!_finite(l.vPosition.x) || !_finite(l.vPosition.y) || !_finite(l.vPosition.z) ||
        !_finite(l.vOrientFront.x) || !_finite(l.vOrientTop.y))
        return;
    l.vVelocity.x = l.vVelocity.y = l.vVelocity.z = 0.0f;
    IDirectSound3DListener_SetAllParameters(s_lis3d, &l, DS3D_DEFERRED);
}

/* rebuild only, the test aid RCCARSRE_SND3DLOG=<s>: every s seconds the listener (place, front, top, and whether
 * DirectSound's right = top x front is the camera's x row: +1, or mirrored: -1) and each heard DS3D channel: the
 * buffer's own 3D position, mode and distances as DirectSound reports them, the source's place in the listener's
 * frame (right, up, front) and its distance */
static void snd3DLog(void)
{
    char *v;
    double now, every;
    int i, n = 0;
    DS3DLISTENER l;
    if (s_3dLog < 0)
        s_3dLog = (v = getenv("RCCARSRE_SND3DLOG")) != NULL && atof(v) > 0.0;
    if (!s_3dLog || !s_lis3d)
        return;
    every = atof(getenv("RCCARSRE_SND3DLOG"));
    now = platTicksMs() * 0.001;
    if (now - s_3dLogT < every)
        return;
    s_3dLogT = now;
    memset(&l, 0, sizeof(l));
    l.dwSize = sizeof(l);
    if (FAILED(IDirectSound3DListener_GetAllParameters(s_lis3d, &l)))
        return;
    {
        float r[3], hand;
        r[0] = l.vOrientTop.y * l.vOrientFront.z - l.vOrientTop.z * l.vOrientFront.y;
        r[1] = l.vOrientTop.z * l.vOrientFront.x - l.vOrientTop.x * l.vOrientFront.z;
        r[2] = l.vOrientTop.x * l.vOrientFront.y - l.vOrientTop.y * l.vOrientFront.x;
        hand = r[0] * s_lisAxis[s_listener][0] + r[1] * s_lisAxis[s_listener][1] + r[2] * s_lisAxis[s_listener][2];
        logLevel(5, "SND3D: listener at %.2f %.2f %.2f front %.2f %.2f %.2f top %.2f %.2f %.2f (right = camera x: "
                    "%.2f), rolloff %.2f, distance factor %.2f, doppler %.2f; switch %i\n", l.vPosition.x,
                 l.vPosition.y, l.vPosition.z, l.vOrientFront.x, l.vOrientFront.y, l.vOrientFront.z, l.vOrientTop.x,
                 l.vOrientTop.y, l.vOrientTop.z, hand, l.flRolloffFactor, l.flDistanceFactor, l.flDopplerFactor, s_3d);
    }
    for (i = 0; i < SND_CHANNELS && n < 12; i++) {
        SNDCHAN *ch = s_chan[i];
        IDirectSound3DBuffer *b;
        DS3DBUFFER p;
        float d[3], rt, up, fr;
        LONG vol = 0;
        if (!ch || !ch->cur || !ch->buf || !(ch->cur->flags & SNDE_DS3D) || !(b = chan3d(ch)))
            continue;
        memset(&p, 0, sizeof(p));
        p.dwSize = sizeof(p);
        if (FAILED(IDirectSound3DBuffer_GetAllParameters(b, &p)))
            continue;
        IDirectSoundBuffer_GetVolume(ch->buf, &vol);
        d[0] = p.vPosition.x - l.vPosition.x, d[1] = p.vPosition.y - l.vPosition.y;
        d[2] = p.vPosition.z - l.vPosition.z;
        fr = d[0] * l.vOrientFront.x + d[1] * l.vOrientFront.y + d[2] * l.vOrientFront.z;
        up = d[0] * l.vOrientTop.x + d[1] * l.vOrientTop.y + d[2] * l.vOrientTop.z;
        rt = d[0] * s_lisAxis[s_listener][0] + d[1] * s_lisAxis[s_listener][1] + d[2] * s_lisAxis[s_listener][2];
        logLevel(5, "SND3D:   %s / %s at %.2f %.2f %.2f (mode %u, min %.1f max %.1f, volume %li): right %.2f up %.2f "
                    "front %.2f, %.2f away\n", ch->name, ch->cur->file->name, p.vPosition.x, p.vPosition.y,
                 p.vPosition.z, (unsigned)p.dwMode, p.flMinDistance, p.flMaxDistance, (long)vol, rt, up, fr,
                 ch->dist);
        n++;
    }
}

/* @ 0x4942b0 (with 0x494ff0)  the frame: the listeners (each camera's position and x axis; a camera at the origin
 * counts as far away), then every channel with a sound: the clock, the end (then the pending sound), the buffer by
 * the audibility, the pan and the volume; paused or muted channels only stop their buffer.
 * n: the cameras, cams: their camera-to-world matrices; the DS3D listener at the first (0x495090), the deferred 3D
 * settings committed every 0.05 s (0x493d80). */
static int s_muted;                 /* sndUpdate's BackgroundSound=0 */
#ifndef RCRE_PLAT_SDL
static void oneShotsReclaim(int all);

/* rebuild only (GitHub issue 2): is the driver's device still there? A looping buffer that plays but stands for a second is
 * a dead one too */
static int deviceGone(DWORD now)
{
    static int seen = -1, same;
    static DWORD changedAt, lookAt, lastPos;
    static IDirectSoundBuffer *last;
    IDirectSoundBuffer *b = NULL;
    DWORD pos = 0;
    int c = sndWatchChanges(), i;
    if (seen < 0)
        seen = c;
    if (c != seen) {
        seen = c;
        changedAt = now | 1;
    }
    if (changedAt && now - changedAt > 700) {   /* (Windows tells it several times in a row) */
        changedAt = 0;
        logMsg("SND: another playback device is the default now");
        return 1;
    }
    if (now - lookAt < 200)
        return 0;
    lookAt = now;
    for (i = 0; i < SND_CHANNELS && !b; i++)
        if (s_chan[i] && s_chan[i]->buf && s_chan[i]->cur && (s_chan[i]->cur->flags & SNDE_LOOP) &&
            s_chan[i]->cur->file->lengthMs > 300 && snd8IsPlaying(s_chan[i]->buf))
            b = s_chan[i]->buf;
    if (!b || FAILED(IDirectSoundBuffer_GetCurrentPosition(b, &pos, NULL))) {
        last = NULL;
        return 0;
    }
    same = b == last && pos == lastPos ? same + 1 : 0;
    last = b;
    lastPos = pos;
    if (same < 6)
        return 0;
    same = 0;
    logMsg("SND: the playing buffers stand still");
    return 1;
}

/* the driver again on the present default device: every file is read again, the channels go on by their own clocks */
static void revive(void)
{
    static DWORD at;
    DWORD now = platTicksMs();
    int i, j, had = s_ds != NULL;
    if (at && now - at < 2000)      /* (not there yet: asked again every 2 s) */
        return;
    at = now | 1;
    if (had) {
        oneShotsReclaim(1);
        for (i = 0; i < SND_CHANNELS; i++)
            if (s_chan[i])
                s_chan[i]->buf = NULL;
        wavesRelease();
        for (i = 0; i < s_nWaves; i++) {
            for (j = 0; j < SND_BUFFERS; j++)
                s_waves[i].used[j] = s_waves[i].fxCap[j] = 0;
            s_waves[i].fxTried = 0;
        }
        rvClose();
        if (s_lis3d)
            IDirectSound3DListener_Release(s_lis3d);
        s_lis3d = NULL;
        if (s_primary)
            IDirectSoundBuffer_Release(s_primary);
        s_primary = NULL;
        IDirectSound8_Release(s_ds);
        s_ds = NULL;
    }
    if (FAILED(DirectSoundCreate8(NULL, &s_ds, NULL)))
        s_ds = NULL;
    if (s_ds && FAILED(IDirectSound8_SetCooperativeLevel(s_ds, g_hWnd, DSSCL_PRIORITY))) {
        IDirectSound8_Release(s_ds);
        s_ds = NULL;
    }
    if (!s_ds) {
        if (had)
            logMsg("SND: no playback device; it is looked for every 2 s");
        return;
    }
    s_lost = 0;
    primary();
    for (i = 0; i < s_nWaves; i++)
        waveFill(&s_waves[i]);
    modernApplyMasterVolume();
    if (s_muted)
        sndPrimarySetVolume(-100.0f);
    logMsg("SND: DirectSound started again: %i files in %u ms", s_nWaves, (unsigned)(platTicksMs() - now));
}
#endif

void sndUpdate(int n, const float *const *cams)
{
    DWORD now;
    unsigned ms;
    int i, run, a;
    s_nListeners = 0;
    s_listener = 0;
#ifndef RCRE_PLAT_SDL
    if (!dsoftActive() && !sndCapOn() && (s_ds || s_lost)) {
        static int aid = -1;        /* rebuild only, a test aid (default off): RCCARSRE_SNDLOST=<s>: the device goes then */
        if (aid < 0)
            aid = getenv("RCCARSRE_SNDLOST") ? atoi(getenv("RCCARSRE_SNDLOST")) * 1000 : 0;
        if (aid > 0 && (aid -= (int)(g_gmp.dt * 1000.0f)) <= 0)
            s_lost = 1, aid = 0;
        if (s_lost || deviceGone(platTicksMs())) {
            s_lost = 1;
            revive();
        }
    }
#endif
    if (!s_ds || n > SND_LISTENERS)
        return;
    {   /* [Sound] BackgroundSound=0: the effects are silent while the game's window is not in front (the
         * original's DirectSound focus behaviour, done here so it always comes back); 1: heard in the background.
         * Not in VR (the headset's app has the focus). The primary volume is saved and restored. */
        static float s_savedDb;
        /* "in the background" = the foreground window belongs to another process (a window of our own, e.g. a
         * dialog or the borderless window's owner, does not count: comparing with g_hWnd alone muted the menus) */
        int back = !g_modern.backgroundSound && !g_modern.vr && platAppInBackground();   /* (plat_win32.c) */
        if (back != s_muted)
            logLevel(5, "SND: the game is %s (BackgroundSound %i)\n", back ? "in the background: silent" : "in front again",
                     g_modern.backgroundSound);
        if (back && !s_muted) {
            sndPrimarySetVolume(-100.0f);
            s_muted = 1;
        } else if (!back && s_muted) {
            /* (the master of the settings, not the value read before the mute: that one was 0 when Windows had
             * remembered a silent exit, and the game then stayed silent in front too) */
            modernApplyMasterVolume();
            s_muted = 0;
        }
        (void)s_savedDb;
    }
    now = sndClock();
    ms = now - s_lastTime;
    if (ms > 100)
        ms = 100;
    s_lastTime = now;
    if (n >= 1) {
        if (!cams)
            return;
        for (i = 0; i < n; i++) {
            mtxGetPos(cams[i], s_lisPos[i]);
            memcpy(s_lisAxis[i], cams[i], sizeof(s_lisAxis[i]));       /* 0x406640 */
            if (fabsf(s_lisPos[i][0]) < 1e-6f && fabsf(s_lisPos[i][1]) < 1e-6f && fabsf(s_lisPos[i][2]) < 1e-6f)
                s_lisPos[i][1] = 2e6f;
        }
        s_nListeners = n;
    }
    listener3D(n >= 1 ? cams[0] : NULL);        /* 0x495090: the main listener (view 0) */
    if (sfxOn())
        sfxFrame((float)ms * 0.001f, n, cams, s_paused);    /* (rebuild only: the [Sound] keys) */
    for (i = 0; i < SND_CHANNELS; i++) {
        SNDCHAN *ch = s_chan[i];
        if (ch && (ch->flags & SNDC_FX))
            chanFxWet(ch, ms);                  /* (rebuild only: [Restored] TunnelReverb's fade) */
        if (!ch || !ch->cur)
            continue;
        if ((s_paused && !(ch->flags & SNDC_INPAUSE)) || (ch->flags & SNDC_MUTED)) {
            chanRun(ch, 0);
            continue;
        }
        if (!chanTime(ch, sfxOn() ? sfxClock(ch, ms) : ms, &run)) {
            sndChannelStopNow(ch);
            if (ch->pending != -1)
                sndChannelPlay(ch, ch->pending);
            continue;
        }
        a = chanAudible(ch);
        if (!chanBuffer(ch, a)) {
            sndChannelStopNow(ch);
            continue;
        }
        if (a) {
            chan3DPlace(ch);                    /* 0x494c70 */
            chanSoftPan(ch);
            chanFx(ch);                         /* 0x4941d0 */
            chanVolume(ch);
            if (sfxOn())
                sfxChannel(ch, voiceOf(ch->buf), 0);
        }
        chanRun(ch, run && a);
    }
    if (sfxOn())
        sfxLate((float)ms * 0.001f);            /* (rebuild only: the live voices, the one-shots, the ambience) */
    s_commit -= (float)ms * 0.001f;             /* (the original: the frame's dt) */
    if (s_commit < 0.0f) {                      /* 0x493d80 every 0.05 s */
        if (s_lis3d)
            IDirectSound3DListener_CommitDeferredSettings(s_lis3d);
        s_commit = 0.05f;
    }
    snd3DLog();
#ifndef RCRE_PLAT_SDL
    if (!dsoftActive())
        rvPump();                               /* (rebuild only: the own reverb, see rvPump) */
#endif
    if (sndCapOn())
        sndCapPump(g_gmp.dt);                   /* (rebuild only: the test aid RCCARSRE_SNDCAP) */
}

/* ---- rebuild only: generated voices under the same rules as the channels ([Sound] EngineSound, the ambience) ---- */
#define SND_LIVES 40
struct SNDLIVE {
    SMBUF *b;
    SNDCHAN *like;                  /* its volume, its mute and its distances (NULL: none) */
    float dB;
    int in3d, play;
    SFXSRC sx;
    float pos[3], minDist, maxDist;
};
static SNDLIVE s_live[SND_LIVES];

SNDLIVE *sndLiveCreate(void (*gen)(void *ctx, float *mono, int frames), void *ctx, SNDCHAN *like, int in3d)
{
    int i;
    if (!s_ds || !sfxOn())
        return NULL;
    for (i = 0; i < SND_LIVES && s_live[i].b; i++)
        ;
    if (i == SND_LIVES)
        return NULL;
    memset(&s_live[i], 0, sizeof(s_live[i]));
    if (!(s_live[i].b = smCreateGen(gen, ctx, in3d)))
        return NULL;
    s_live[i].like = like;
    s_live[i].in3d = in3d;
    /* (0 in the file: DirectSound's default 1 m stays, as for the channel (chan3D's 1e-6 test); 0 itself is silence: until
     * 2026-12-29 the AI cars' live engines were not heard) */
    s_live[i].minDist = like && like->minDist >= 1e-6f ? like->minDist : 1.0f;
    s_live[i].maxDist = like ? like->maxDist : 50.0f;
    sfxSrcInit(&s_live[i].sx);
    s_live[i].sx.fresh = 1;
    return &s_live[i];
}

SFXSRC *sndLiveSrc(SNDLIVE *l)
{
    return &l->sx;
}

void sndLiveRange(SNDLIVE *l, float minDist, float maxDist)
{
    l->minDist = minDist;
    l->maxDist = maxDist;
}

/* once a frame: heard (or not) at a place; the velocity is found by sndfx.c */
void sndLiveSet(SNDLIVE *l, int play, float dB, const float *pos)
{
    if (!l)
        return;
    l->play = play;
    l->dB = dB;
    if (pos)
        memcpy(l->pos, pos, sizeof(l->pos));
}

void sndLiveFree(SNDLIVE *l)
{
    if (!l || !l->b)
        return;
    smStop(l->b);
    smRelease(l->b);
    l->b = NULL;
}

/* sfxLate's part: the live voices' volume and place (the split screen: by the nearest listener, no direction, as the
 * channels' software path) */
void sndLiveFrame(void)
{
    static const float zero[3];
    int i, k;
    for (i = 0; i < SND_LIVES; i++) {
        SNDLIVE *l = &s_live[i];
        float dB, dist = 0.0f;
        int play;
        if (!l->b)
            continue;
        play = l->play && s_on && !(s_paused && !(l->like && (l->like->flags & SNDC_INPAUSE))) &&
               !(l->like && (l->like->flags & SNDC_MUTED));
        if (l->in3d) {
            dist = 2e6f;
            for (k = 0; k < s_nListeners; k++) {
                float x = l->pos[0] - s_lisPos[k][0], y = l->pos[1] - s_lisPos[k][1], z = l->pos[2] - s_lisPos[k][2];
                float d = sqrtf(x * x + y * y + z * z);
                if (d < dist)
                    dist = d;
            }
            play = play && dist <= l->maxDist;
        }
        if (!play) {
            if (smPlaying(l->b))
                smStop(l->b);
            l->sx.fresh = 1;
            continue;
        }
        dB = l->dB + s_master + (l->like ? l->like->volume : 0.0f);
        if (l->in3d) {
            sm3DDistances(l->b, l->minDist, l->maxDist, 0);
            if (s_nListeners > 1) {
                sm3DMode(l->b, SM_MODE_DISABLE, 0);
                dB += dist > l->minDist && l->maxDist > l->minDist ? -20.0f * (dist - l->minDist) / (l->maxDist - l->minDist) : 0.0f;
            } else {
                sm3DMode(l->b, SM_MODE_NORMAL, 0);
                sm3DPosition(l->b, l->pos, 0);
                sm3DVelocity(l->b, zero, 0);
            }
        }
        smSetVolume(l->b, (int)(dB * 100.0f));
        if (l->like && l->like->fxKeep >= 0 && g_modern.tunnelReverb && !sfxSpaces()) {    /* ([Restored] TunnelReverb) */
            SNDI3DL2 p = g_sndI3dl2Presets[l->like->fxKeep];
            p.room = l->like->fxWet <= 0.0001f ? -10000 : (int)(p.room + 2000.0 * log10((double)l->like->fxWet));
            smSetReverb(l->b, l->like->fxWet > 0.0f ? (const SMREVERB *)&p : NULL);
        }
        sfxSource(&l->sx, l->b, l->in3d ? l->pos : NULL, l->sx.fresh);
        l->sx.fresh = 0;
        if (!smPlaying(l->b))
            smPlay(l->b, 1);
    }
}

/* a channel's file as the game plays it: its name, bytes (memFree), the signature of its source, its volume */
unsigned char *sndChannelFile(SNDCHAN *ch, int index, unsigned *size, unsigned *sig, float *dB, const char **name)
{
    SNDENTRY *e = sndChannelSound(ch, index);
    if (!e || !e->file || e->file->ph)
        return NULL;
    if (sig)
        *sig = e->file->sig;
    if (dB)
        *dB = e->volume;
    if (name)
        *name = e->file->name;
    return size ? sndGameSoundFile(e->file->name, size) : NULL;
}

/* ---- the tables ---- */

typedef struct SNDREC {             /* a record of snd.dat / chn.dat (0x484250: +0x04 name, +0x44 volume, +0x48 on) */
    char name[0x40];
    int volume;
    int on;
} SNDREC;

/* the chunk file's records (see the file header): a header of 10 bytes; a chunk is a word tag and the absolute offset
 * of the next one; list 0x0260 { 0x4061 name, 0x3063 volume, 0x3064 enabled } */
static int tableLoad(const char *file, SNDREC **out)
{
    char path[MAX_PATH];
    unsigned size = 0, off = 10, end, o2;
    unsigned char *buf;
    SNDREC *rec = NULL;
    int n = 0, cap = 0;
    *out = NULL;
    if (!pathMake("Sound", file, path) || !(buf = (unsigned char *)tioLoadFile(path, &size)))
        return 0;
    while (off + 6 <= size) {
        unsigned tag = buf[off] | buf[off + 1] << 8;
        end = rd32(buf + off + 2);
        if (end <= off || end > size)
            break;
        if (tag == 0x0260) {
            SNDREC r;
            memset(&r, 0, sizeof(r));
            r.volume = 100;
            r.on = 1;
            for (o2 = off + 6; o2 + 6 <= end;) {
                unsigned t2 = buf[o2] | buf[o2 + 1] << 8, e2 = rd32(buf + o2 + 2);
                if (e2 <= o2 || e2 > end)
                    break;
                if (t2 == 0x4061)
                    lstrcpynA(r.name, (const char *)buf + o2 + 6,
                              (int)(e2 - o2 - 6 < sizeof(r.name) ? e2 - o2 - 6 + 1 : sizeof(r.name)));
                else if (t2 == 0x3063 && e2 - o2 >= 10)
                    r.volume = (int)rd32(buf + o2 + 6);
                else if (t2 == 0x3064 && e2 - o2 >= 10)
                    r.on = (int)rd32(buf + o2 + 6);
                o2 = e2;
            }
            if (n == cap) {
                SNDREC *grown = (SNDREC *)memCalloc((size_t)(cap + 64), sizeof(SNDREC));
                if (!grown)
                    break;
                if (rec)
                    memcpy(grown, rec, (size_t)n * sizeof(SNDREC));
                memFree(rec);
                rec = grown;
                cap += 64;
            }
            rec[n++] = r;
        }
        off = end;
    }
    memFree(buf);
    *out = rec;
    return n;
}

/* @ 0x484250  the record with the name (case-sensitive) */
static const SNDREC *tableFind(const SNDREC *rec, int n, const char *name)
{
    int i;
    for (i = 0; i < n; i++)
        if (!strcmp(rec[i].name, name))
            return &rec[i];
    return NULL;
}

/* @ 0x483fa0  the sound table (0x484110: every loaded sound's volume = the record's - 100 dB) and the channel
 * table (0x484030: a channel whose record is off is muted) */
void sndTablesApply(void)
{
    SNDREC *rec;
    const SNDREC *r;
    int n, i, j, applied = 0, muted = 0;
    if (!s_ds)
        return;
    n = tableLoad("snd.ini", &rec);
    for (i = 0; i < SND_CHANNELS; i++) {
        SNDCHAN *ch = s_chan[i];
        if (!ch)
            continue;
        for (j = 0; j < ch->n; j++)
            if (ch->e[j].file && (r = tableFind(rec, n, ch->e[j].file->name)) != NULL) {
                ch->e[j].volume = (float)r->volume - 100.0f;
                logLevel(6, "write sound volume: %s - %f\n", ch->e[j].file->name, (double)ch->e[j].volume);
                applied++;
            }
    }
    memFree(rec);
    logLevel(5, "SND: snd.ini %i record(s), %i sound volume(s) set\n", n, applied);
    n = tableLoad("chn.ini", &rec);
    for (i = 0; i < SND_CHANNELS; i++) {
        SNDCHAN *ch = s_chan[i];
        if (!ch || !n || !(r = tableFind(rec, n, ch->name)))
            continue;
        if (!r->on) {
            ch->flags |= SNDC_MUTED;
            muted++;
        } else
            ch->flags &= ~SNDC_MUTED;
    }
    memFree(rec);
    logLevel(5, "SND: chn.ini %i record(s), %i channel(s) muted\n", n, muted);
}

/* rebuild only (the Mods screen's live reload, src\modern\modreload.c; not in the original, whose files stay loaded
 * until the driver ends): every loaded sound file whose source changed (another mod's file, or the game's own again)
 * is read again into the same record, so the channels' entries keep pointing at it. The channels playing such a
 * file are stopped first; the looping ones start again. Then the tables. The number of files read again. */
int sndReloadChanged(void)
{
    int i, j, k, n = 0;
    if (!s_ds)
        return 0;
    for (i = 0; i < s_nWaves; i++) {
        SNDWAVE *w = &s_waves[i];
        SNDCHAN *again[16];
        int nAgain = 0, idx[16];
        if (waveSig(w->name) == w->sig)
            continue;
        for (k = 0; k < SND_CHANNELS; k++) {
            SNDCHAN *ch = s_chan[k];
            if (!ch || !ch->cur || ch->cur->file != w)
                continue;
            if (((ch->cur->flags & SNDE_LOOP) || (ch->flags & SNDC_AUTOPLAY)) && nAgain < 16) {
                again[nAgain] = ch;
                idx[nAgain++] = ch->curIndex;
            }
            sndChannelStopNow(ch);
        }
        for (j = SND_BUFFERS - 1; j >= 0; j--) {
            if (w->fx[j])
                IDirectSoundFXI3DL2Reverb_Release(w->fx[j]);
            w->fx[j] = NULL;
            w->fxCap[j] = 0;
            if (w->buf[j])
                IDirectSoundBuffer_Release(w->buf[j]);
            w->buf[j] = NULL;
            w->used[j] = 0;
        }
        w->fxTried = 0;
        w->lengthMs = w->bytesPerSec = 0;
        waveFill(w);
        logLevel(5, "SND: live reload: %s read again%s\n", w->name, w->buf[0] ? "" : " (now missing / not playable)");
        n++;
        for (k = 0; k < nAgain; k++)
            sndChannelPlay(again[k], idx[k]);
    }
    sndTablesApply();
    return n;
}

/* ---- rebuild only: one-shot sounds of the mods' Lua scripts (rc.playSound, src\modern\luamod.c) ----
 * Not in the original. A RIFF WAVE PCM (the game's own sound file, or a mod's sound converted by modsnd.c
 * sndMakeWave) played once as a 2D sound at the effects' master volume, in a buffer of its own (at most 32 at a time;
 * the finished ones are given back at the next request). Use_Sound off or no driver: nothing plays. They are not part
 * of the channel layer: the pause holds the looped and the placed ones (oneShotsPause; a 2D one, short, plays
 * out), sndOneShotsStop ends them all. API 1.4: a
 * handle each (sndPlayWaveH), looped ones, placed ones (sndWavePlace: the channels' software attenuation and pan)
 * and panned ones. */
#define SND_ONESHOTS 32
static IDirectSoundBuffer *s_oneShot[SND_ONESHOTS];
static unsigned s_oneShotGen[SND_ONESHOTS];    /* (modern Lua API 1.4: a looped one's handle carries it) */
static float s_oneShotDb[SND_ONESHOTS];         /* (API 1.4) its own volume, dB */
static IDirectSound3DBuffer *s_oneShot3d[SND_ONESHOTS];    /* (API 1.4) a placed one's 3D interface */
static int s_oneShotLoop[SND_ONESHOTS];
static SFXSRC s_oneShotSx[SND_ONESHOTS];        /* (the [Sound] keys) */
static float s_oneShotPos[SND_ONESHOTS][3];
static int s_oneShotPlaced[SND_ONESHOTS];
static int s_oneShotHeld[SND_ONESHOTS];         /* stopped by the pause, to go on after it */

static void oneShotsReclaim(int all)
{
    int i;
    for (i = 0; i < SND_ONESHOTS; i++)
        if (s_oneShot[i] && (all || (!s_oneShotHeld[i] && !snd8IsPlaying(s_oneShot[i])))) {
            s_oneShotLoop[i] = s_oneShotHeld[i] = 0;
            if (s_oneShot3d[i])
                IDirectSound3DBuffer_Release(s_oneShot3d[i]);
            s_oneShot3d[i] = NULL;
            IDirectSoundBuffer_Stop(s_oneShot[i]);
            IDirectSoundBuffer_Release(s_oneShot[i]);
            s_oneShot[i] = NULL;
        }
}

/* the race's pause (0x83): the world's sounds of the scripts stand, as the channels do, and go on from there. (Until
 * 2026-12-29 they went on in the pause: the user heard the extension tracks' traffic in it) */
static void oneShotsPause(int on)
{
    int i;
    for (i = 0; i < SND_ONESHOTS; i++) {
        if (!s_oneShot[i])
            continue;
        if (on && !s_oneShotHeld[i] && (s_oneShotLoop[i] || s_oneShot3d[i] || s_oneShotPlaced[i]) &&
            snd8IsPlaying(s_oneShot[i])) {
            IDirectSoundBuffer_Stop(s_oneShot[i]);
            s_oneShotHeld[i] = 1;
        } else if (!on && s_oneShotHeld[i]) {
            IDirectSoundBuffer_Play(s_oneShot[i], 0, 0, s_oneShotLoop[i] ? DSBPLAY_LOOPING : 0);
            s_oneShotHeld[i] = 0;
        }
    }
}

void sndOneShotsStop(void)
{
    oneShotsReclaim(1);
}

/* 1 when it plays */
int sndPlayWave(const unsigned char *data, unsigned size, float dB)
{
    return sndPlayWaveH(data, size, dB, 0) != 0;
}

unsigned sndPlayWaveH(const unsigned char *data, unsigned size, float dB, int loop)
{
    return sndPlayWaveH3(data, size, dB, loop, 0);
}

/* rebuild only (modern Lua API 1.4, rc.playSound{loop = true / car = / pos =}): one of these sounds, looped until
 * sndWaveStop when loop is set (a looped one is kept by the reclaim: it never ends by itself), placed in the world
 * (in3d: a DirectSound 3D buffer as the channels' point sounds get, mono, the listener at the main camera; without
 * the 3D driver a panned 2D one placed by sndWavePlace's software path); its handle, 0 when it does not play */
unsigned sndPlayWaveH3(const unsigned char *data, unsigned size, float dB, int loop, int in3d)
{
    const unsigned char *p, *fmt = NULL, *pcm = NULL;
    unsigned len, pcmLen = 0;
    DSBUFFERDESC desc;
    WAVEFORMATEX wf;
    IDirectSoundBuffer *buf = NULL;
    void *a1, *a2;
    DWORD n1, n2;
    int i;
    if (!s_ds || !s_on || !data || size < 12 || memcmp(data, "RIFF", 4) || memcmp(data + 8, "WAVE", 4))
        return 0;
    for (p = data + 12; p + 8 <= data + size; p += 8 + ((len + 1) & ~1u)) {
        len = rd32(p + 4);
        if (p + 8 + len > data + size)
            len = (unsigned)(data + size - p - 8);
        if (!memcmp(p, "fmt ", 4) && len >= 16)
            fmt = p + 8;
        else if (!memcmp(p, "data", 4)) {
            pcm = p + 8;
            pcmLen = len;
        }
    }
    if (!fmt || !pcm || !pcmLen || (fmt[0] | fmt[1] << 8) != WAVE_FORMAT_PCM)
        return 0;
    oneShotsReclaim(0);
    for (i = 0; i < SND_ONESHOTS && s_oneShot[i]; i++)
        ;
    if (i == SND_ONESHOTS)
        return 0;
    memset(&wf, 0, sizeof(wf));
    wf.wFormatTag = WAVE_FORMAT_PCM;
    wf.nChannels = (WORD)(fmt[2] | fmt[3] << 8);
    wf.nSamplesPerSec = rd32(fmt + 4);
    wf.nAvgBytesPerSec = rd32(fmt + 8);
    wf.nBlockAlign = (WORD)(fmt[12] | fmt[13] << 8);
    wf.wBitsPerSample = (WORD)(fmt[14] | fmt[15] << 8);
    unsigned char *mono = NULL;
    in3d = in3d && s_3d && s_lis3d && (wf.wBitsPerSample == 8 || wf.wBitsPerSample == 16) && wf.nChannels <= 2;
    if (in3d && wf.nChannels == 2) {        /* (a 3D buffer is mono: the copy mixed down, as waveFill does) */
        if (!(mono = (unsigned char *)memAlloc(pcmLen)))
            return 0;
        memcpy(mono, pcm, pcmLen);
        pcmLen = monoMix(mono, pcmLen, &wf);
        pcm = mono;
    }
    memset(&desc, 0, sizeof(desc));
    desc.dwSize = sizeof(desc);
    desc.dwFlags = DSBCAPS_CTRLVOLUME | (in3d ? DSBCAPS_CTRL3D : DSBCAPS_CTRLPAN) | DSBCAPS_STATIC |
                   DSBCAPS_GLOBALFOCUS | DSBCAPS_GETCURRENTPOSITION2;
    desc.dwBufferBytes = pcmLen - pcmLen % (wf.nBlockAlign ? wf.nBlockAlign : 1);
    desc.lpwfxFormat = &wf;
    if (in3d)
        desc.guid3DAlgorithm = DS3DALG_DEFAULT;
    if (!desc.dwBufferBytes || FAILED(IDirectSound8_CreateSoundBuffer(s_ds, &desc, &buf, NULL)) ||
        FAILED(IDirectSoundBuffer_Lock(buf, 0, desc.dwBufferBytes, &a1, &n1, &a2, &n2, 0))) {
        if (buf)
            IDirectSoundBuffer_Release(buf);
        memFree(mono);
        return 0;
    }
    memcpy(a1, pcm, n1);
    if (a2)
        memcpy(a2, pcm + n1, n2);
    IDirectSoundBuffer_Unlock(buf, a1, n1, a2, n2);
    memFree(mono);
    s_oneShot3d[i] = NULL;
    if (in3d && SUCCEEDED(IDirectSoundBuffer_QueryInterface(buf, &IID_IDirectSound3DBuffer,
                                                            (void **)&s_oneShot3d[i])))
        IDirectSound3DBuffer_SetMode(s_oneShot3d[i], DS3DMODE_NORMAL, DS3D_IMMEDIATE);
    snd8SetVolume(buf, s_master + dB);
    s_oneShotPlaced[i] = 0;
    if (sfxOn()) {                              /* (rebuild only: the [Sound] keys) */
        sfxSrcInit(&s_oneShotSx[i]);
        s_oneShotSx[i].role = SFXR_SCRIPT;
        sfxSource(&s_oneShotSx[i], voiceOf(buf), NULL, 1);
    }
    if (FAILED(IDirectSoundBuffer_Play(buf, 0, 0, loop ? DSBPLAY_LOOPING : 0))) {
        IDirectSoundBuffer_Release(buf);
        return 0;
    }
    s_oneShot[i] = buf;
    s_oneShotHeld[i] = 0;
    s_oneShotLoop[i] = loop != 0;
    s_oneShotGen[i] = (s_oneShotGen[i] + 1) & 0xffffff;
    s_oneShotDb[i] = dB;
    return (unsigned)i + 1 + (s_oneShotGen[i] << 8);
}

static IDirectSoundBuffer *waveOf(unsigned h)
{
    unsigned i = (h & 0xff) - 1;
    return h && i < SND_ONESHOTS && s_oneShot[i] && s_oneShotGen[i] == h >> 8 ? s_oneShot[i] : NULL;
}

/* rebuild only (modern Lua API 1.4, rc.playSound{car = / pos =}): a sound of a handle placed in the world. A 3D one
 * (sndPlayWaveH3) as the channels' DS3D point sounds: its position, minDist and maxDist (DirectSound's rolloff, the
 * listener's 0.25: full within minDist, quieter beyond, no quieter past maxDist), in the split screen 2D and not
 * panned, as the original keeps it there. Else the channels' software path (0x494ce0): no attenuation up to minDist
 * from the nearest listener, then linearly to -20 dB at maxDist (and -20 dB beyond: a placed one-shot is never cut
 * off); with one listener the pan is -attenuation times the cosine between the listener's x axis and the direction
 * to the source, with more none. Called again whenever the source or the listeners move. */
void sndWavePlace(unsigned h, const float *pos, float minDist, float maxDist)
{
    IDirectSoundBuffer *b = waveOf(h);
    IDirectSound3DBuffer *b3 = b ? s_oneShot3d[(h & 0xff) - 1] : NULL;
    float dist = 2e6f, att = 0.0f, pan = 0.0f, dir[3];
    int i;
    if (!b || s_nListeners < 1)
        return;
    memcpy(s_oneShotPos[(h & 0xff) - 1], pos, sizeof(s_oneShotPos[0]));
    if (sfxOn() && !s_oneShotPlaced[(h & 0xff) - 1]) {
        s_oneShotPlaced[(h & 0xff) - 1] = 1;
        sfxSource(&s_oneShotSx[(h & 0xff) - 1], voiceOf(b), pos, 1);
    }
    if (b3) {
        if (s_nListeners < 2) {
            IDirectSound3DBuffer_SetMode(b3, DS3DMODE_NORMAL, DS3D_IMMEDIATE);
            IDirectSound3DBuffer_SetMinDistance(b3, minDist > 0.1f ? minDist : 0.1f, DS3D_IMMEDIATE);
            IDirectSound3DBuffer_SetMaxDistance(b3, maxDist > minDist ? maxDist : minDist + 0.1f, DS3D_IMMEDIATE);
            IDirectSound3DBuffer_SetPosition(b3, pos[0], pos[1], pos[2], DS3D_IMMEDIATE);
            snd8SetVolume(b, s_master + s_oneShotDb[(h & 0xff) - 1]);
            return;
        }
        IDirectSound3DBuffer_SetMode(b3, DS3DMODE_DISABLE, DS3D_IMMEDIATE);
    }
    for (i = 0; i < s_nListeners; i++) {
        float x = pos[0] - s_lisPos[i][0], y = pos[1] - s_lisPos[i][1], z = pos[2] - s_lisPos[i][2];
        float d = (float)sqrt(x * x + y * y + z * z);
        if (d < dist)
            dist = d;
    }
    if (dist > minDist) {
        float f = maxDist > minDist ? (dist - minDist) / (maxDist - minDist) : 1.0f;
        att = (f > 1.0f ? 1.0f : f) * -20.0f;
        if (s_nListeners < 2) {
            dir[0] = pos[0] - s_lisPos[s_listener][0];
            dir[1] = pos[1] - s_lisPos[s_listener][1];
            dir[2] = pos[2] - s_lisPos[s_listener][2];
            pan = (float)(-(double)att * vecCosAngle(s_lisAxis[s_listener], dir));
        }
    }
    snd8SetVolume(b, s_master + s_oneShotDb[(h & 0xff) - 1] + att);
    if (!b3)
        snd8SetPan(b, pan);
}

/* (API 1.4, rc.playSound{pan =}) a sound of a handle panned: -1 left .. 1 right (at most 30 dB apart) */
void sndWavePan(unsigned h, float pan)
{
    IDirectSoundBuffer *b = waveOf(h);
    if (b)
        snd8SetPan(b, (pan < -1.0f ? -1.0f : pan > 1.0f ? 1.0f : pan) * 30.0f);
}

/* (API 1.4, rc.playSound{panTo =}) panned towards a point as the main listener hears it: the cosine between its x
 * axis and the direction, times 15 dB; returns that cosine (0 without a listener) */
float sndWavePanTo(unsigned h, const float *pos)
{
    IDirectSoundBuffer *b = waveOf(h);
    float dir[3], c;
    if (s_nListeners < 1)
        return 0.0f;
    dir[0] = pos[0] - s_lisPos[s_listener][0];
    dir[1] = 0.0f;
    dir[2] = pos[2] - s_lisPos[s_listener][2];
    if (dir[0] * dir[0] + dir[2] * dir[2] < 1e-6f)
        return 0.0f;
    c = (float)vecCosAngle(s_lisAxis[s_listener], dir);
    if (b)
        snd8SetPan(b, c * 15.0f);
    return c;
}

/* (API 1.4, rc.levelAmbient) the level's ambience muted or heard again: the looping sounds of the map's SNCH, the
 * level objects' channels and the water's; their one-shot sounds (a prop's or a stone's hit, voices) and the cars',
 * the effects' and the menus' channels stay; the channels with a looping sound logged */
void sndAmbientMute(int on)
{
    int i, n = 0;
    if (on == s_ambientMuted)
        return;
    s_ambientMuted = on;
    for (i = 0; i < SND_CHANNELS; i++) {
        SNDCHAN *ch = s_chan[i];
        int k, loops = 0;
        if (!ch || !ch->ambient)
            continue;
        for (k = 0; k < ch->n; k++)
            loops |= (ch->e[k].flags & SNDE_LOOP) != 0;
        if (!loops)
            continue;                   /* (no looping sound: impacts, voices; never muted) */
        ch->lastVol = 1e9f;             /* (the volume set again at the next update) */
        if (ch->buf && ch->cur)
            chanVolume(ch);
        n++;
        logLevel(5, "SND: level ambience channel %s %s\n", ch->name, on ? "muted" : "heard again");
    }
    logLevel(5, "SND: %i level ambience channel(s) %s\n", n, on ? "muted" : "heard again");
}

void sndChannelSetAmbient(SNDCHAN *ch, int on)
{
    if (ch)
        ch->ambient = on;
}

/* rebuild only (the [Sound] keys): the scripts' and the weather's sounds once a frame; their role (weather.c) */
void sndOneShotFrame(void)
{
    int i;
    for (i = 0; i < SND_ONESHOTS; i++)
        if (s_oneShot[i])
            sfxSource(&s_oneShotSx[i], voiceOf(s_oneShot[i]), s_oneShotPlaced[i] ? s_oneShotPos[i] : NULL, 0);
}

void sndWaveRole(unsigned h, int role, float strength)
{
    unsigned i = (h & 0xff) - 1;
    if (!waveOf(h))
        return;
    s_oneShotSx[i].role = role;
    s_oneShotSx[i].strength = strength;
    if (sfxOn())
        sfxSource(&s_oneShotSx[i], voiceOf(s_oneShot[i]), NULL, 1);
}

/* rebuild only (sndamb.c): the file of the ambience channel of that name (its start), NULL: none; whether one of the
 * level's ambience channels is heard now with a file of that name */
const char *sndAmbientFile(const char *chan)
{
    int i;
    for (i = 0; i < SND_CHANNELS; i++)
        if (s_chan[i] && s_chan[i]->ambient && !_strnicmp(s_chan[i]->name, chan, strlen(chan)) && s_chan[i]->n > 0 &&
            s_chan[i]->e[0].file)
            return s_chan[i]->e[0].file->name;
    return NULL;
}

int sndAmbientHeard(const char *file)
{
    int i;
    for (i = 0; i < SND_CHANNELS; i++)
        if (s_chan[i] && s_chan[i]->ambient && s_chan[i]->cur && s_chan[i]->buf && s_chan[i]->cur->file &&
            !_strnicmp(s_chan[i]->cur->file->name, file, strlen(file)))
            return 1;
    return 0;
}

/* the sound of a handle still plays */
int sndWavePlaying(unsigned h)
{
    unsigned i = (h & 0xff) - 1;
    return h && i < SND_ONESHOTS && s_oneShot[i] && s_oneShotGen[i] == h >> 8 &&
           (s_oneShotHeld[i] || snd8IsPlaying(s_oneShot[i]));
}

/* the sound of a handle stopped (nothing when it has ended or the handle is stale) */
void sndWaveStop(unsigned h)
{
    unsigned i = (h & 0xff) - 1;
    if (!h || i >= SND_ONESHOTS || !s_oneShot[i] || s_oneShotGen[i] != h >> 8)
        return;
    IDirectSoundBuffer_Stop(s_oneShot[i]);
    if (s_oneShot3d[i])
        IDirectSound3DBuffer_Release(s_oneShot3d[i]);
    s_oneShot3d[i] = NULL;
    IDirectSoundBuffer_Release(s_oneShot[i]);
    s_oneShot[i] = NULL;
    s_oneShotLoop[i] = s_oneShotHeld[i] = 0;
}

/* rebuild only (modern Weather, src\modern\weather.c: the rain's loop follows the rain's strength): a 2D sound of a
 * handle at a new volume (dB, under the effects' master as when it began) */
void sndWaveVolume(unsigned h, float dB)
{
    IDirectSoundBuffer *b = waveOf(h);
    if (!b)
        return;
    s_oneShotDb[(h & 0xff) - 1] = dB;
    snd8SetVolume(b, s_master + dB);
}

/* rebuild only (modern PadSpeaker, src\modern\padspk.c): a game sound's file by name as waveFill reads it
 * (<SoundPath>\<name>.wav / .au, RIFF WAVE; a mod's replacement included), memFree; NULL when there is none */
unsigned char *sndGameSoundFile(const char *name, unsigned *size)
{
    char path[MAX_PATH];
    *size = 0;
    if (!name || wavePath(name, path) == 2)
        return NULL;
    return (unsigned char *)tioLoadFile(path, size);
}

/* rebuild only (modern PadSpeaker): the effects' master as a gain (0 with the effects off) */
float sndEffectsGain(void)
{
    return s_on ? powf(10.0f, s_master / 20.0f) : 0.0f;
}

/* the game's sound of that name (<SoundPath>\<name>.wav / .au, the mods' replacements included), 1 when it plays */
int sndPlayGameSound(const char *name, float dB)
{
    char path[MAX_PATH];
    unsigned size = 0;
    unsigned char *data;
    int ok;
    if (!s_ds || !s_on || wavePath(name, path) == 2 || !(data = (unsigned char *)tioLoadFile(path, &size)))
        return 0;
    ok = sndPlayWave(data, size, dB);
    memFree(data);
    return ok;
}
