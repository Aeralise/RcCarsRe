/* dsmix.h - the DirectSound 8 subset src\sound\snd.c calls, on the software mixer (new code, not in the original;
 * 2026-11-17, phase 2 of the Linux plan, _re\research\reimpl\linux.md 3). Included by snd.c instead of dsound.h /
 * mmreg.h in the SDL3 build (RCRE_PLAT_SDL); the Win32 build keeps DirectSound. Same names, types, units and
 * results as DirectSound for what snd.c uses, so snd.c itself stays one source for both builds (the way d3d8emu.c
 * stands in for Direct3D 8):
 *   - DirectSoundCreate8 opens the default playback device through SDL (smSdlOpen, src\sound\sndmix_sdl.c);
 *   - a secondary buffer collects its PCM through Lock / Unlock (snd.c fills a static buffer once) and becomes an
 *     SMBUF at the first Unlock; DuplicateSoundBuffer shares the PCM; a stereo 3D buffer fails to be created, as
 *     DirectSound's does (snd.c mixes such files down to mono first);
 *   - IDirectSound3DBuffer is the buffer itself (QueryInterface adds a reference), its settings are mirrored here
 *     for GetAllParameters (the SND3D test aid);
 *   - the primary buffer only carries the master volume and the listener (IDirectSound3DListener);
 *   - cones (SetConeAngles / SetConeOrientation) are accepted and ignored: snd.c sets 360 / 360, i.e. no cone. */
#ifndef DSMIX_H
#define DSMIX_H

#include <stdlib.h>
#include <string.h>
#include "sndmix.h"

#ifndef _WIN32
#define WAVE_FORMAT_PCM 1
typedef struct WAVEFORMATEX {
    WORD wFormatTag, nChannels;
    DWORD nSamplesPerSec, nAvgBytesPerSec;
    WORD nBlockAlign, wBitsPerSample, cbSize;
} WAVEFORMATEX;
#endif

typedef struct D3DVECTOR {
    float x, y, z;
} D3DVECTOR;

typedef struct DSBUFFERDESC {
    DWORD dwSize, dwFlags, dwBufferBytes, dwReserved;
    WAVEFORMATEX *lpwfxFormat;
    GUID guid3DAlgorithm;
} DSBUFFERDESC;

typedef struct DS3DBUFFER {
    DWORD dwSize;
    D3DVECTOR vPosition, vVelocity;
    DWORD dwInsideConeAngle, dwOutsideConeAngle;
    D3DVECTOR vConeOrientation;
    LONG lConeOutsideVolume;
    float flMinDistance, flMaxDistance;
    DWORD dwMode;
} DS3DBUFFER;

typedef struct DS3DLISTENER {
    DWORD dwSize;
    D3DVECTOR vPosition, vVelocity, vOrientFront, vOrientTop;
    float flDistanceFactor, flRolloffFactor, flDopplerFactor;
} DS3DLISTENER;

#define DS_OK ((HRESULT)0)
#define DSERR_GENERIC ((HRESULT)0x80004005L)
#define DSERR_INVALIDPARAM ((HRESULT)0x80070057L)
#define DSERR_NODRIVER ((HRESULT)0x88780078L)
#define DSERR_CONTROLUNAVAIL ((HRESULT)0x8878001EL)
#define DSSCL_PRIORITY 2
#define DSBCAPS_PRIMARYBUFFER 0x1
#define DSBCAPS_STATIC 0x2
#define DSERR_INVALIDCALL ((HRESULT)0x88780032L)
#define DSERR_BUFFERTOOSMALL ((HRESULT)0x887800B4L)
#define DSBCAPS_CTRLFX 0x200
#define DSBSIZE_FX_MIN 150          /* ms: an FX buffer's shortest length (DirectSound fails a shorter one) */
#define DSBCAPS_CTRL3D 0x10
#define DSBCAPS_CTRLPAN 0x40
#define DSBCAPS_CTRLVOLUME 0x80
#define DSBCAPS_GLOBALFOCUS 0x8000
#define DSBCAPS_GETCURRENTPOSITION2 0x10000
#define DSBCAPS_MUTE3DATMAXDISTANCE 0x20000
#define DSBPLAY_LOOPING 0x1
#define DSBSTATUS_PLAYING 0x1
#define DSBSTATUS_LOOPING 0x4
#define DS3D_IMMEDIATE 0
#define DS3D_DEFERRED 1
#define DS3DMODE_NORMAL 0
#define DS3DMODE_HEADRELATIVE 1
#define DS3DMODE_DISABLE 2

static const GUID DS3DALG_DEFAULT = {0, 0, 0, {0, 0, 0, 0, 0, 0, 0, 0}};
static const int IID_IDirectSound3DBuffer = 1;
static const int IID_IDirectSound3DListener = 2;
static const int IID_IDirectSoundBuffer8 = 3;
static const int IID_IDirectSoundFXI3DL2Reverb8 = 4;
static const GUID GUID_DSFX_STANDARD_I3DL2REVERB = {0xef985e71, 0xd5c7, 0x42d4,
                                                    {0xba, 0x4d, 0x2d, 0x07, 0x3e, 0x2e, 0x96, 0xf4}};

/* DirectSound FX (added 2026-11-17, [Restored] TunnelReverb): the I3DL2 reverb only, on the mixer's smSetReverb */
typedef struct DSFXI3DL2Reverb {
    LONG lRoom, lRoomHF;
    float flRoomRolloffFactor, flDecayTime, flDecayHFRatio;
    LONG lReflections;
    float flReflectionsDelay;
    LONG lReverb;
    float flReverbDelay, flDiffusion, flDensity, flHFReference;
} DSFXI3DL2Reverb;

typedef struct DSEFFECTDESC {
    DWORD dwSize, dwFlags;
    GUID guidDSFXClass;
    size_t dwReserved1, dwReserved2;
} DSEFFECTDESC;

typedef struct IDirectSound8 {
    int open;
} IDirectSound8;

typedef struct IDirectSoundBuffer {
    int refs, primary, is3d;
    DWORD flags;                    /* DSBCAPS_* (a control the buffer lacks fails, as in DirectSound) */
    SMBUF *sm;                      /* NULL until the first Unlock */
    unsigned char *staging;         /* Lock's memory until then */
    unsigned bytes;
    WAVEFORMATEX wf;
    DS3DBUFFER p3d;                 /* the 3D settings as set (GetAllParameters) */
    int volume;                     /* the primary buffer's (the master) */
    int fxOn;                       /* SetFX gave it the I3DL2 reverb */
} IDirectSoundBuffer, IDirectSound3DBuffer, IDirectSoundBuffer8, IDirectSoundFXI3DL2Reverb8;

typedef struct IDirectSound3DListener {
    DS3DLISTENER l;
} IDirectSound3DListener;

static IDirectSound8 s_dsmDev;
static IDirectSoundBuffer s_dsmPrimary;
static IDirectSound3DListener s_dsmListener;

static HRESULT DirectSoundCreate8(const void *guid, IDirectSound8 **out, void *outer)
{
    (void)guid;
    (void)outer;
    *out = NULL;
    if (!s_dsmDev.open && !smSdlOpen())
        return DSERR_NODRIVER;
    s_dsmDev.open = 1;
    memset(&s_dsmListener, 0, sizeof(s_dsmListener));       /* DirectSound's listener defaults */
    s_dsmListener.l.dwSize = sizeof(DS3DLISTENER);
    s_dsmListener.l.vOrientFront.z = 1.0f;
    s_dsmListener.l.vOrientTop.y = 1.0f;
    s_dsmListener.l.flDistanceFactor = s_dsmListener.l.flRolloffFactor = s_dsmListener.l.flDopplerFactor = 1.0f;
    *out = &s_dsmDev;
    return DS_OK;
}

static HRESULT IDirectSound8_SetCooperativeLevel(IDirectSound8 *ds, void *hwnd, DWORD level)
{
    (void)ds;
    (void)hwnd;
    (void)level;
    return DS_OK;
}

static unsigned long IDirectSound8_Release(IDirectSound8 *ds)
{
    if (ds && ds->open) {
        smSdlClose();
        ds->open = 0;
    }
    return 0;
}

static HRESULT IDirectSound8_CreateSoundBuffer(IDirectSound8 *ds, const DSBUFFERDESC *d, IDirectSoundBuffer **out,
                                               void *outer)
{
    IDirectSoundBuffer *b;
    const WAVEFORMATEX *wf = d->lpwfxFormat;
    (void)ds;
    (void)outer;
    *out = NULL;
    if (d->dwFlags & DSBCAPS_PRIMARYBUFFER) {
        s_dsmPrimary.refs++;
        s_dsmPrimary.primary = 1;
        *out = &s_dsmPrimary;
        return DS_OK;
    }
    if (!wf || wf->wFormatTag != WAVE_FORMAT_PCM || (wf->nChannels != 1 && wf->nChannels != 2) ||
        (wf->wBitsPerSample != 8 && wf->wBitsPerSample != 16) || !d->dwBufferBytes)
        return DSERR_INVALIDPARAM;
    if ((d->dwFlags & DSBCAPS_CTRL3D) && wf->nChannels != 1)
        return DSERR_INVALIDPARAM;  /* (DirectSound: a 3D buffer is mono) */
    if ((d->dwFlags & DSBCAPS_CTRLFX) && (unsigned long long)d->dwBufferBytes * 1000 <
                                            (unsigned long long)wf->nAvgBytesPerSec * DSBSIZE_FX_MIN)
        return DSERR_BUFFERTOOSMALL;    /* (DirectSound: an FX buffer holds at least 150 ms) */
    b = (IDirectSoundBuffer *)calloc(1, sizeof(*b));
    if (!b || !(b->staging = (unsigned char *)malloc(d->dwBufferBytes))) {
        free(b);
        return DSERR_GENERIC;
    }
    b->refs = 1;
    b->is3d = (d->dwFlags & DSBCAPS_CTRL3D) != 0;
    b->flags = d->dwFlags;
    b->bytes = d->dwBufferBytes;
    b->wf = *wf;
    b->p3d.dwSize = sizeof(DS3DBUFFER);
    b->p3d.flMinDistance = 1.0f;
    b->p3d.flMaxDistance = 1e9f;
    b->p3d.dwInsideConeAngle = b->p3d.dwOutsideConeAngle = 360;
    *out = b;
    return DS_OK;
}

static HRESULT IDirectSound8_DuplicateSoundBuffer(IDirectSound8 *ds, IDirectSoundBuffer *src, IDirectSoundBuffer **out)
{
    IDirectSoundBuffer *b;
    (void)ds;
    *out = NULL;
    if (src && (src->flags & DSBCAPS_CTRLFX))
        return DSERR_INVALIDCALL;   /* (DirectSound: an FX buffer can't be duplicated) */
    if (!src || !src->sm || !(b = (IDirectSoundBuffer *)calloc(1, sizeof(*b))))
        return DSERR_GENERIC;
    *b = *src;
    b->refs = 1;
    b->staging = NULL;
    b->sm = smDuplicate(src->sm);
    if (!b->sm) {
        free(b);
        return DSERR_GENERIC;
    }
    *out = b;
    return DS_OK;
}

static unsigned long IDirectSoundBuffer_Release(IDirectSoundBuffer *b)
{
    if (!b || b->primary)
        return 0;
    if (--b->refs > 0)
        return (unsigned long)b->refs;
    smRelease(b->sm);
    free(b->staging);
    free(b);
    return 0;
}
#define IDirectSound3DBuffer_Release IDirectSoundBuffer_Release
#define IDirectSoundBuffer8_Release IDirectSoundBuffer_Release
#define IDirectSoundFXI3DL2Reverb_Release IDirectSoundBuffer_Release

static HRESULT IDirectSoundBuffer_QueryInterface(IDirectSoundBuffer *b, const int *iid, void **out)
{
    *out = NULL;
    if (iid == &IID_IDirectSound3DListener && b->primary) {
        *out = &s_dsmListener;
        return DS_OK;
    }
    if (iid == &IID_IDirectSoundBuffer8 && !b->primary) {
        b->refs++;
        *out = b;
        return DS_OK;
    }
    if (iid == &IID_IDirectSound3DBuffer && b->is3d) {
        b->refs++;
        *out = b;
        return DS_OK;
    }
    return DSERR_INVALIDPARAM;
}

static HRESULT IDirectSoundBuffer_Lock(IDirectSoundBuffer *b, DWORD off, DWORD bytes, void **a1, DWORD *n1, void **a2,
                                       DWORD *n2, DWORD flags)
{
    (void)flags;
    if (!b->staging || off + bytes > b->bytes)
        return DSERR_INVALIDPARAM;
    *a1 = b->staging + off;
    *n1 = bytes;
    *a2 = NULL;
    *n2 = 0;
    return DS_OK;
}

static HRESULT IDirectSoundBuffer_Unlock(IDirectSoundBuffer *b, void *a1, DWORD n1, void *a2, DWORD n2)
{
    (void)a1;
    (void)n1;
    (void)a2;
    (void)n2;
    if (!b->sm && b->staging) {
        b->sm = smCreate(b->staging, b->bytes, b->wf.nChannels, b->wf.wBitsPerSample, (int)b->wf.nSamplesPerSec,
                         b->is3d);
        free(b->staging);
        b->staging = NULL;
    }
    return b->sm ? DS_OK : DSERR_GENERIC;
}

static HRESULT IDirectSoundBuffer_SetVolume(IDirectSoundBuffer *b, LONG v)
{
    if (b->primary) {
        b->volume = v < -10000 ? -10000 : v > 0 ? 0 : (int)v;
        smSetMaster(b->volume);
    } else
        smSetVolume(b->sm, (int)v);
    return DS_OK;
}

static HRESULT IDirectSoundBuffer_GetVolume(IDirectSoundBuffer *b, LONG *v)
{
    *v = b->primary ? b->volume : smGetVolume(b->sm);
    return DS_OK;
}

static HRESULT IDirectSoundBuffer_SetPan(IDirectSoundBuffer *b, LONG v)
{
    if (!(b->flags & DSBCAPS_CTRLPAN))
        return DSERR_CONTROLUNAVAIL;
    smSetPan(b->sm, (int)v);
    return DS_OK;
}

static HRESULT IDirectSoundBuffer_GetPan(IDirectSoundBuffer *b, LONG *v)
{
    if (!(b->flags & DSBCAPS_CTRLPAN))
        return DSERR_CONTROLUNAVAIL;    /* (*v untouched; the 3D buffers have no pan control) */
    *v = smGetPan(b->sm);
    return DS_OK;
}

static HRESULT IDirectSoundBuffer_GetStatus(IDirectSoundBuffer *b, DWORD *s)
{
    *s = smPlaying(b->sm) ? DSBSTATUS_PLAYING : 0;
    return DS_OK;
}

static HRESULT IDirectSoundBuffer_SetCurrentPosition(IDirectSoundBuffer *b, DWORD pos)
{
    smSetPosition(b->sm, pos);
    return DS_OK;
}

static HRESULT IDirectSoundBuffer_Play(IDirectSoundBuffer *b, DWORD r1, DWORD prio, DWORD flags)
{
    (void)r1;
    (void)prio;
    if (!b->sm)
        return DSERR_GENERIC;
    smPlay(b->sm, (flags & DSBPLAY_LOOPING) != 0);
    return DS_OK;
}

static HRESULT IDirectSoundBuffer_Stop(IDirectSoundBuffer *b)
{
    smStop(b->sm);
    return DS_OK;
}

/* ---- IDirectSoundBuffer8's effects: the I3DL2 reverb only (its object is the buffer itself) ---- */
static void dsmReverb(IDirectSoundBuffer *b, const DSFXI3DL2Reverb *p)
{
    SMREVERB r;
    r.room = (int)p->lRoom, r.roomHF = (int)p->lRoomHF;
    r.roomRolloff = p->flRoomRolloffFactor, r.decayTime = p->flDecayTime, r.decayHFRatio = p->flDecayHFRatio;
    r.reflections = (int)p->lReflections, r.reflectionsDelay = p->flReflectionsDelay;
    r.reverb = (int)p->lReverb, r.reverbDelay = p->flReverbDelay;
    r.diffusion = p->flDiffusion, r.density = p->flDensity, r.hfReference = p->flHFReference;
    smSetReverb(b->sm, &r);
}

static HRESULT IDirectSoundBuffer8_SetFX(IDirectSoundBuffer8 *b, DWORD n, DSEFFECTDESC *desc, DWORD *results)
{
    static const DSFXI3DL2Reverb def = {-1000, -100, 0.0f, 1.49f, 0.83f, -2602, 0.007f, 200, 0.011f, 100.0f, 100.0f,
                                        5000.0f};   /* (DirectSound's defaults of the I3DL2 reverb) */
    if (!(b->flags & DSBCAPS_CTRLFX))
        return DSERR_CONTROLUNAVAIL;
    if (smPlaying(b->sm))
        return DSERR_INVALIDCALL;   /* (DirectSound: only while stopped) */
    if (n == 0) {
        b->fxOn = 0;
        smSetReverb(b->sm, NULL);
        return DS_OK;
    }
    if (n != 1 || !desc || memcmp(&desc->guidDSFXClass, &GUID_DSFX_STANDARD_I3DL2REVERB, sizeof(GUID)))
        return DSERR_INVALIDPARAM;
    if (results)
        results[0] = 0;
    b->fxOn = 1;
    dsmReverb(b, &def);
    return DS_OK;
}

static HRESULT IDirectSoundBuffer8_GetObjectInPath(IDirectSoundBuffer8 *b, const GUID *obj, DWORD index,
                                                   const int *iid, void **out)
{
    *out = NULL;
    if (!b->fxOn || index != 0 || iid != &IID_IDirectSoundFXI3DL2Reverb8 ||
        memcmp(obj, &GUID_DSFX_STANDARD_I3DL2REVERB, sizeof(GUID)))
        return DSERR_INVALIDPARAM;
    b->refs++;
    *out = b;
    return DS_OK;
}

static HRESULT IDirectSoundFXI3DL2Reverb_SetAllParameters(IDirectSoundFXI3DL2Reverb8 *b, const DSFXI3DL2Reverb *p)
{
    if (!b->fxOn)
        return DSERR_INVALIDCALL;
    dsmReverb(b, p);
    return DS_OK;
}

/* ---- IDirectSound3DBuffer (the buffer itself) ---- */
static HRESULT IDirectSound3DBuffer_SetMode(IDirectSound3DBuffer *b, DWORD mode, DWORD apply)
{
    b->p3d.dwMode = mode;
    sm3DMode(b->sm, (int)mode, apply == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT IDirectSound3DBuffer_SetMinDistance(IDirectSound3DBuffer *b, float v, DWORD apply)
{
    b->p3d.flMinDistance = v;
    sm3DDistances(b->sm, b->p3d.flMinDistance, b->p3d.flMaxDistance, apply == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT IDirectSound3DBuffer_SetMaxDistance(IDirectSound3DBuffer *b, float v, DWORD apply)
{
    b->p3d.flMaxDistance = v;
    sm3DDistances(b->sm, b->p3d.flMinDistance, b->p3d.flMaxDistance, apply == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT IDirectSound3DBuffer_SetPosition(IDirectSound3DBuffer *b, float x, float y, float z, DWORD apply)
{
    float p[3];
    p[0] = x, p[1] = y, p[2] = z;
    b->p3d.vPosition.x = x, b->p3d.vPosition.y = y, b->p3d.vPosition.z = z;
    sm3DPosition(b->sm, p, apply == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT IDirectSound3DBuffer_SetVelocity(IDirectSound3DBuffer *b, float x, float y, float z, DWORD apply)
{
    float v[3];
    v[0] = x, v[1] = y, v[2] = z;
    b->p3d.vVelocity.x = x, b->p3d.vVelocity.y = y, b->p3d.vVelocity.z = z;
    sm3DVelocity(b->sm, v, apply == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT IDirectSound3DBuffer_SetConeAngles(IDirectSound3DBuffer *b, DWORD in, DWORD out, DWORD apply)
{
    (void)apply;
    b->p3d.dwInsideConeAngle = in;
    b->p3d.dwOutsideConeAngle = out;
    return DS_OK;
}

static HRESULT IDirectSound3DBuffer_SetConeOrientation(IDirectSound3DBuffer *b, float x, float y, float z, DWORD apply)
{
    (void)apply;
    b->p3d.vConeOrientation.x = x, b->p3d.vConeOrientation.y = y, b->p3d.vConeOrientation.z = z;
    return DS_OK;
}

static HRESULT IDirectSound3DBuffer_GetAllParameters(IDirectSound3DBuffer *b, DS3DBUFFER *p)
{
    *p = b->p3d;
    return DS_OK;
}

/* ---- IDirectSound3DListener ---- */
static void dsmListenerApply(const DS3DLISTENER *l, int deferred)
{
    float pos[3], front[3], top[3], vel[3];
    pos[0] = l->vPosition.x, pos[1] = l->vPosition.y, pos[2] = l->vPosition.z;
    front[0] = l->vOrientFront.x, front[1] = l->vOrientFront.y, front[2] = l->vOrientFront.z;
    top[0] = l->vOrientTop.x, top[1] = l->vOrientTop.y, top[2] = l->vOrientTop.z;
    vel[0] = l->vVelocity.x, vel[1] = l->vVelocity.y, vel[2] = l->vVelocity.z;
    smListener(pos, front, top, vel, deferred);
    smListenerFactors(l->flRolloffFactor, l->flDistanceFactor, l->flDopplerFactor);
}

static unsigned long IDirectSound3DListener_Release(IDirectSound3DListener *l)
{
    (void)l;
    return 0;
}

static HRESULT IDirectSound3DListener_SetDistanceFactor(IDirectSound3DListener *l, float v, DWORD apply)
{
    l->l.flDistanceFactor = v;
    dsmListenerApply(&l->l, apply == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT IDirectSound3DListener_SetRolloffFactor(IDirectSound3DListener *l, float v, DWORD apply)
{
    l->l.flRolloffFactor = v;
    dsmListenerApply(&l->l, apply == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT IDirectSound3DListener_GetAllParameters(IDirectSound3DListener *l, DS3DLISTENER *out)
{
    *out = l->l;
    return DS_OK;
}

static HRESULT IDirectSound3DListener_SetAllParameters(IDirectSound3DListener *l, const DS3DLISTENER *in, DWORD apply)
{
    l->l = *in;
    l->l.dwSize = sizeof(DS3DLISTENER);
    dsmListenerApply(&l->l, apply == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT IDirectSound3DListener_CommitDeferredSettings(IDirectSound3DListener *l)
{
    (void)l;
    smCommit();
    return DS_OK;
}

#endif
