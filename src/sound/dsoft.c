/* DirectSound 8's interfaces on the rebuild's own mixer (new code, not in the original; 2026-12-29; Win32 builds only,
 * the SDL build has include\dsmix.h instead). With one of the [Sound] keys on (or the capture sink RCCARSRE_SNDCAP),
 * snd.c gets its IDirectSound8 from here instead of DirectSoundCreate8, so the whole "snd8" layer runs unchanged over
 * src\sound\sndmix.c / sndmixx.c, whose output goes to WASAPI (sndout.c) or to a file (sndcap.c).
 * Only what snd.c calls is there; the rest answers DSERR_UNSUPPORTED. The units, the results and the refusals (a 3D
 * buffer is mono, an FX buffer can't be duplicated and takes its FX only while stopped) are DirectSound's.
 * The primary buffer's volume is the process session's volume, as with DirectSound (measured 2026-12-29: primary
 * -1000 -> session 0.32, -2000 -> 0.10), so the music, which DirectShow plays in the same session, follows it too. */
#if defined(_WIN32) && !defined(RCRE_PLAT_SDL)      /* (the SDL build has dsmix.h and SDL audio) */
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <mmreg.h>
#include <dsound.h>
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "sndmix.h"
#include "dsoft.h"

typedef struct DEV {
    const struct IDirectSound8Vtbl *vt;
    LONG refs;
} DEV;

typedef struct BUF {
    const struct IDirectSoundBuffer8Vtbl *vt;              /* the buffer (also as IDirectSoundBuffer) */
    const struct IDirectSound3DBufferVtbl *vt3d;           /* its 3D part */
    const struct IDirectSoundFXI3DL2ReverbVtbl *vtFx;     /* its reverb */
    LONG refs;
    int primary, is3d, fxOn;
    DWORD flags;
    SMBUF *sm;                      /* NULL until the first Unlock */
    unsigned char *staging;
    unsigned bytes;
    WAVEFORMATEX wf;
    DS3DBUFFER p3d;
    LONG volume;                    /* the primary's */
} BUF;

typedef struct LIS {
    const struct IDirectSound3DListenerVtbl *vt;
    DS3DLISTENER l;
} LIS;

#define OF3D(p) ((BUF *)((char *)(p) - offsetof(BUF, vt3d)))
#define OFFX(p) ((BUF *)((char *)(p) - offsetof(BUF, vtFx)))
#define UNS DSERR_UNSUPPORTED

static DEV s_dev;
static BUF s_prim;
static LIS s_lis;
static int s_cap;                   /* the capture sink instead of the device */

SMBUF *dsoftVoice(void *b)
{
    BUF *u = (BUF *)b;
    return u && s_dev.refs && u->vt == s_prim.vt ? u->sm : NULL;
}

int dsoftActive(void)
{
    return s_dev.refs != 0;
}

/* ---- the buffer ---- */

static ULONG bufAddRef(BUF *b)
{
    return b->primary ? 1 : (ULONG)++b->refs;
}

static ULONG bufRelease(BUF *b)
{
    if (b->primary)
        return 0;
    if (--b->refs > 0)
        return (ULONG)b->refs;
    smRelease(b->sm);
    free(b->staging);
    free(b);
    return 0;
}

static HRESULT bufQuery(BUF *b, REFIID iid, void **out)
{
    *out = NULL;
    if (b->primary) {
        if (!IsEqualGUID(iid, &IID_IDirectSound3DListener))
            return E_NOINTERFACE;
        *out = &s_lis;
        return DS_OK;
    }
    if (IsEqualGUID(iid, &IID_IDirectSoundBuffer8) || IsEqualGUID(iid, &IID_IDirectSoundBuffer))
        *out = b;
    else if (IsEqualGUID(iid, &IID_IDirectSound3DBuffer) && b->is3d)
        *out = &b->vt3d;
    else
        return E_NOINTERFACE;
    b->refs++;
    return DS_OK;
}

#define B(T) BUF *b = (BUF *)T
static HRESULT STDMETHODCALLTYPE bQuery(IDirectSoundBuffer8 *t, REFIID iid, void **out) { return bufQuery((BUF *)t, iid, out); }
static ULONG STDMETHODCALLTYPE bAdd(IDirectSoundBuffer8 *t) { return bufAddRef((BUF *)t); }
static ULONG STDMETHODCALLTYPE bRel(IDirectSoundBuffer8 *t) { return bufRelease((BUF *)t); }
static HRESULT STDMETHODCALLTYPE bCaps(IDirectSoundBuffer8 *t, LPDSBCAPS c) { (void)t, (void)c; return UNS; }

static HRESULT STDMETHODCALLTYPE bPos(IDirectSoundBuffer8 *t, LPDWORD play, LPDWORD write)
{
    B(t);
    DWORD p = smGetPosition(b->sm);
    if (play)
        *play = p;
    if (write)
        *write = p;
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bFormat(IDirectSoundBuffer8 *t, LPWAVEFORMATEX f, DWORD n, LPDWORD w) { (void)t, (void)f, (void)n, (void)w; return UNS; }

static HRESULT STDMETHODCALLTYPE bGetVol(IDirectSoundBuffer8 *t, LPLONG v)
{
    B(t);
    *v = b->primary ? b->volume : smGetVolume(b->sm);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bGetPan(IDirectSoundBuffer8 *t, LPLONG v)
{
    B(t);
    if (!(b->flags & DSBCAPS_CTRLPAN))
        return DSERR_CONTROLUNAVAIL;
    *v = smGetPan(b->sm);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bGetFreq(IDirectSoundBuffer8 *t, LPDWORD v) { (void)t, (void)v; return UNS; }

static HRESULT STDMETHODCALLTYPE bStatus(IDirectSoundBuffer8 *t, LPDWORD s)
{
    B(t);
    *s = smPlaying(b->sm) ? DSBSTATUS_PLAYING : 0;
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bInit(IDirectSoundBuffer8 *t, LPDIRECTSOUND d, LPCDSBUFFERDESC c) { (void)t, (void)d, (void)c; return UNS; }

static HRESULT STDMETHODCALLTYPE bLock(IDirectSoundBuffer8 *t, DWORD off, DWORD bytes, LPVOID *a1, LPDWORD n1, LPVOID *a2,
                                       LPDWORD n2, DWORD flags)
{
    B(t);
    (void)flags;
    if (!b->staging || off + bytes > b->bytes)
        return DSERR_INVALIDPARAM;
    *a1 = b->staging + off;
    *n1 = bytes;
    if (a2)
        *a2 = NULL;
    if (n2)
        *n2 = 0;
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bPlay(IDirectSoundBuffer8 *t, DWORD r, DWORD prio, DWORD flags)
{
    B(t);
    (void)r, (void)prio;
    if (!b->sm)
        return DSERR_GENERIC;
    smPlay(b->sm, (flags & DSBPLAY_LOOPING) != 0);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bSetPos(IDirectSoundBuffer8 *t, DWORD pos)
{
    smSetPosition(((BUF *)t)->sm, pos);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bSetFormat(IDirectSoundBuffer8 *t, LPCWAVEFORMATEX f) { (void)t, (void)f; return DS_OK; }

static HRESULT STDMETHODCALLTYPE bSetVol(IDirectSoundBuffer8 *t, LONG v)
{
    B(t);
    v = v < -10000 ? -10000 : v > 0 ? 0 : v;
    if (b->primary) {
        b->volume = v;
        /* (at the bottom the stream itself is silent too: -mute is then exact zeros, whatever the session does) */
        smSetMaster(v <= -10000 || s_cap ? (int)v : 0);
        if (!s_cap)
            sndOutVolume(smDbGain((int)v));
    } else
        smSetVolume(b->sm, (int)v);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bSetPan(IDirectSoundBuffer8 *t, LONG v)
{
    B(t);
    if (!(b->flags & DSBCAPS_CTRLPAN))
        return DSERR_CONTROLUNAVAIL;
    smSetPan(b->sm, (int)v);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bSetFreq(IDirectSoundBuffer8 *t, DWORD v)
{
    smSetFrequency(((BUF *)t)->sm, (int)v);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bStop(IDirectSoundBuffer8 *t)
{
    smStop(((BUF *)t)->sm);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bUnlock(IDirectSoundBuffer8 *t, LPVOID a1, DWORD n1, LPVOID a2, DWORD n2)
{
    B(t);
    (void)a1, (void)n1, (void)a2, (void)n2;
    if (!b->sm && b->staging) {
        b->sm = smCreate(b->staging, b->bytes, b->wf.nChannels, b->wf.wBitsPerSample, (int)b->wf.nSamplesPerSec, b->is3d);
        free(b->staging);
        b->staging = NULL;
    }
    return b->sm ? DS_OK : DSERR_GENERIC;
}

static HRESULT STDMETHODCALLTYPE bRestore(IDirectSoundBuffer8 *t) { (void)t; return DS_OK; }

static void fxPut(BUF *b, const DSFXI3DL2Reverb *p)
{
    SMREVERB r;
    r.room = (int)p->lRoom, r.roomHF = (int)p->lRoomHF;
    r.roomRolloff = p->flRoomRolloffFactor, r.decayTime = p->flDecayTime, r.decayHFRatio = p->flDecayHFRatio;
    r.reflections = (int)p->lReflections, r.reflectionsDelay = p->flReflectionsDelay;
    r.reverb = (int)p->lReverb, r.reverbDelay = p->flReverbDelay;
    r.diffusion = p->flDiffusion, r.density = p->flDensity, r.hfReference = p->flHFReference;
    smSetReverb(b->sm, &r);
}

static HRESULT STDMETHODCALLTYPE bSetFX(IDirectSoundBuffer8 *t, DWORD n, LPDSEFFECTDESC d, LPDWORD res)
{
    static const DSFXI3DL2Reverb def = {-1000, -100, 0.0f, 1.49f, 0.83f, -2602, 0.007f, 200, 0.011f, 100.0f, 100.0f, 5000.0f};
    B(t);
    if (!(b->flags & DSBCAPS_CTRLFX))
        return DSERR_CONTROLUNAVAIL;
    if (smPlaying(b->sm))
        return DSERR_INVALIDCALL;
    if (!n) {
        b->fxOn = 0;
        smSetReverb(b->sm, NULL);
        return DS_OK;
    }
    if (n != 1 || !d || !IsEqualGUID(&d->guidDSFXClass, &GUID_DSFX_STANDARD_I3DL2REVERB))
        return DSERR_INVALIDPARAM;
    if (res)
        res[0] = 0;
    b->fxOn = 1;
    fxPut(b, &def);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE bAcquire(IDirectSoundBuffer8 *t, DWORD f, DWORD n, LPDWORD r) { (void)t, (void)f, (void)n, (void)r; return UNS; }

static HRESULT STDMETHODCALLTYPE bPath(IDirectSoundBuffer8 *t, REFGUID obj, DWORD i, REFGUID iid, LPVOID *out)
{
    B(t);
    *out = NULL;
    if (!b->fxOn || i || !IsEqualGUID(iid, &IID_IDirectSoundFXI3DL2Reverb8) ||
        !IsEqualGUID(obj, &GUID_DSFX_STANDARD_I3DL2REVERB))
        return DSERR_OBJECTNOTFOUND;
    b->refs++;
    *out = &b->vtFx;
    return DS_OK;
}

static const struct IDirectSoundBuffer8Vtbl s_bufVt = {
    bQuery, bAdd, bRel, bCaps, bPos, bFormat, bGetVol, bGetPan, bGetFreq, bStatus, bInit, bLock, bPlay, bSetPos, bSetFormat,
    bSetVol, bSetPan, bSetFreq, bStop, bUnlock, bRestore, bSetFX, bAcquire, bPath};

/* ---- its reverb ---- */
static HRESULT STDMETHODCALLTYPE fQuery(IDirectSoundFXI3DL2Reverb8 *t, REFIID iid, void **out) { return bufQuery(OFFX(t), iid, out); }
static ULONG STDMETHODCALLTYPE fAdd(IDirectSoundFXI3DL2Reverb8 *t) { return bufAddRef(OFFX(t)); }
static ULONG STDMETHODCALLTYPE fRel(IDirectSoundFXI3DL2Reverb8 *t) { return bufRelease(OFFX(t)); }

static HRESULT STDMETHODCALLTYPE fSet(IDirectSoundFXI3DL2Reverb8 *t, LPCDSFXI3DL2Reverb p)
{
    if (!OFFX(t)->fxOn)
        return DSERR_INVALIDCALL;
    fxPut(OFFX(t), p);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE fGet(IDirectSoundFXI3DL2Reverb8 *t, LPDSFXI3DL2Reverb p) { (void)t, (void)p; return UNS; }
static HRESULT STDMETHODCALLTYPE fSetP(IDirectSoundFXI3DL2Reverb8 *t, DWORD p) { (void)t, (void)p; return UNS; }
static HRESULT STDMETHODCALLTYPE fGetP(IDirectSoundFXI3DL2Reverb8 *t, LPDWORD p) { (void)t, (void)p; return UNS; }
static HRESULT STDMETHODCALLTYPE fSetQ(IDirectSoundFXI3DL2Reverb8 *t, LONG p) { (void)t, (void)p; return UNS; }
static HRESULT STDMETHODCALLTYPE fGetQ(IDirectSoundFXI3DL2Reverb8 *t, LONG *p) { (void)t, (void)p; return UNS; }
static const struct IDirectSoundFXI3DL2ReverbVtbl s_fxVt = {fQuery, fAdd, fRel, fSet, fGet, fSetP, fGetP, fSetQ, fGetQ};

/* ---- its 3D part ---- */
static HRESULT STDMETHODCALLTYPE dQuery(IDirectSound3DBuffer *t, REFIID iid, void **out) { return bufQuery(OF3D(t), iid, out); }
static ULONG STDMETHODCALLTYPE dAdd(IDirectSound3DBuffer *t) { return bufAddRef(OF3D(t)); }
static ULONG STDMETHODCALLTYPE dRel(IDirectSound3DBuffer *t) { return bufRelease(OF3D(t)); }
static HRESULT STDMETHODCALLTYPE dGetAll(IDirectSound3DBuffer *t, LPDS3DBUFFER p) { *p = OF3D(t)->p3d; return DS_OK; }
static HRESULT STDMETHODCALLTYPE dGetAng(IDirectSound3DBuffer *t, LPDWORD a, LPDWORD b) { (void)t, (void)a, (void)b; return UNS; }
static HRESULT STDMETHODCALLTYPE dGetV(IDirectSound3DBuffer *t, D3DVECTOR *v) { (void)t, (void)v; return UNS; }
static HRESULT STDMETHODCALLTYPE dGetL(IDirectSound3DBuffer *t, LPLONG v) { (void)t, (void)v; return UNS; }
static HRESULT STDMETHODCALLTYPE dGetF(IDirectSound3DBuffer *t, D3DVALUE *v) { (void)t, (void)v; return UNS; }
static HRESULT STDMETHODCALLTYPE dGetMode(IDirectSound3DBuffer *t, LPDWORD v) { *v = OF3D(t)->p3d.dwMode; return DS_OK; }
static HRESULT STDMETHODCALLTYPE dSetAll(IDirectSound3DBuffer *t, LPCDS3DBUFFER p, DWORD a) { (void)t, (void)p, (void)a; return UNS; }

static HRESULT STDMETHODCALLTYPE dSetAng(IDirectSound3DBuffer *t, DWORD in, DWORD out, DWORD a)
{
    (void)a;                        /* (snd.c sets 360 / 360: no cone) */
    OF3D(t)->p3d.dwInsideConeAngle = in;
    OF3D(t)->p3d.dwOutsideConeAngle = out;
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE dSetOri(IDirectSound3DBuffer *t, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a)
{
    BUF *b = OF3D(t);
    (void)a;
    b->p3d.vConeOrientation.x = x, b->p3d.vConeOrientation.y = y, b->p3d.vConeOrientation.z = z;
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE dSetOut(IDirectSound3DBuffer *t, LONG v, DWORD a) { (void)a; OF3D(t)->p3d.lConeOutsideVolume = v; return DS_OK; }

static HRESULT STDMETHODCALLTYPE dSetMax(IDirectSound3DBuffer *t, D3DVALUE v, DWORD a)
{
    BUF *b = OF3D(t);
    b->p3d.flMaxDistance = v;
    sm3DDistances(b->sm, b->p3d.flMinDistance, v, a == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE dSetMin(IDirectSound3DBuffer *t, D3DVALUE v, DWORD a)
{
    BUF *b = OF3D(t);
    b->p3d.flMinDistance = v;
    sm3DDistances(b->sm, v, b->p3d.flMaxDistance, a == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE dSetMode(IDirectSound3DBuffer *t, DWORD m, DWORD a)
{
    BUF *b = OF3D(t);
    b->p3d.dwMode = m;
    sm3DMode(b->sm, (int)m, a == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE dSetPos(IDirectSound3DBuffer *t, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a)
{
    BUF *b = OF3D(t);
    float p[3];
    b->p3d.vPosition.x = p[0] = x, b->p3d.vPosition.y = p[1] = y, b->p3d.vPosition.z = p[2] = z;
    sm3DPosition(b->sm, p, a == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE dSetVel(IDirectSound3DBuffer *t, D3DVALUE x, D3DVALUE y, D3DVALUE z, DWORD a)
{
    BUF *b = OF3D(t);
    float p[3];
    b->p3d.vVelocity.x = p[0] = x, b->p3d.vVelocity.y = p[1] = y, b->p3d.vVelocity.z = p[2] = z;
    sm3DVelocity(b->sm, p, a == DS3D_DEFERRED);
    return DS_OK;
}

static const struct IDirectSound3DBufferVtbl s_3dVt = {
    dQuery, dAdd, dRel, dGetAll, dGetAng, dGetV, dGetL, dGetF, dGetF, dGetMode, dGetV, dGetV, dSetAll, dSetAng, dSetOri, dSetOut,
    dSetMax, dSetMin, dSetMode, dSetPos, dSetVel};

/* ---- the listener ---- */
static void lisPut(int deferred)
{
    const DS3DLISTENER *l = &s_lis.l;
    smListener(&l->vPosition.x, &l->vOrientFront.x, &l->vOrientTop.x, &l->vVelocity.x, deferred);
    smListenerFactors(l->flRolloffFactor, l->flDistanceFactor, l->flDopplerFactor);
}

static HRESULT STDMETHODCALLTYPE lQuery(IDirectSound3DListener *t, REFIID iid, void **out) { (void)t, (void)iid; *out = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE lAdd(IDirectSound3DListener *t) { (void)t; return 1; }
static HRESULT STDMETHODCALLTYPE lGetAll(IDirectSound3DListener *t, LPDS3DLISTENER l) { (void)t; *l = s_lis.l; return DS_OK; }
static HRESULT STDMETHODCALLTYPE lGetF(IDirectSound3DListener *t, D3DVALUE *v) { (void)t, (void)v; return UNS; }
static HRESULT STDMETHODCALLTYPE lGetO(IDirectSound3DListener *t, D3DVECTOR *a, D3DVECTOR *b) { (void)t, (void)a, (void)b; return UNS; }
static HRESULT STDMETHODCALLTYPE lGetV(IDirectSound3DListener *t, D3DVECTOR *v) { (void)t, (void)v; return UNS; }

static HRESULT STDMETHODCALLTYPE lSetAll(IDirectSound3DListener *t, LPCDS3DLISTENER l, DWORD a)
{
    (void)t;
    s_lis.l = *l;
    s_lis.l.dwSize = sizeof(DS3DLISTENER);
    lisPut(a == DS3D_DEFERRED);
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE lSetDist(IDirectSound3DListener *t, D3DVALUE v, DWORD a) { (void)t; s_lis.l.flDistanceFactor = v; lisPut(a == DS3D_DEFERRED); return DS_OK; }
static HRESULT STDMETHODCALLTYPE lSetDop(IDirectSound3DListener *t, D3DVALUE v, DWORD a) { (void)t; s_lis.l.flDopplerFactor = v; lisPut(a == DS3D_DEFERRED); return DS_OK; }
static HRESULT STDMETHODCALLTYPE lSetOri(IDirectSound3DListener *t, D3DVALUE a, D3DVALUE b, D3DVALUE c, D3DVALUE d, D3DVALUE e, D3DVALUE f, DWORD g)
{
    (void)t, (void)a, (void)b, (void)c, (void)d, (void)e, (void)f, (void)g;
    return UNS;
}
static HRESULT STDMETHODCALLTYPE lSetV(IDirectSound3DListener *t, D3DVALUE a, D3DVALUE b, D3DVALUE c, DWORD g) { (void)t, (void)a, (void)b, (void)c, (void)g; return UNS; }
static HRESULT STDMETHODCALLTYPE lSetRoll(IDirectSound3DListener *t, D3DVALUE v, DWORD a) { (void)t; s_lis.l.flRolloffFactor = v; lisPut(a == DS3D_DEFERRED); return DS_OK; }
static HRESULT STDMETHODCALLTYPE lCommit(IDirectSound3DListener *t) { (void)t; smCommit(); return DS_OK; }

static const struct IDirectSound3DListenerVtbl s_lisVt = {
    lQuery, lAdd, lAdd, lGetAll, lGetF, lGetF, lGetO, lGetV, lGetF, lGetV, lSetAll, lSetDist, lSetDop, lSetOri, lSetV, lSetRoll,
    lSetV, lCommit};

/* ---- the device ---- */
static HRESULT STDMETHODCALLTYPE gQuery(IDirectSound8 *t, REFIID iid, void **out) { (void)t, (void)iid; *out = NULL; return E_NOINTERFACE; }
static ULONG STDMETHODCALLTYPE gAdd(IDirectSound8 *t) { (void)t; return (ULONG)++s_dev.refs; }

static ULONG STDMETHODCALLTYPE gRelease(IDirectSound8 *t)
{
    (void)t;
    if (--s_dev.refs > 0)
        return (ULONG)s_dev.refs;
    s_dev.refs = 0;
    if (s_cap)
        sndCapClose();
    else
        sndOutClose();
    smTerm();
    return 0;
}

static BUF *bufNew(void)
{
    BUF *b = (BUF *)calloc(1, sizeof(*b));
    if (b) {
        b->vt = &s_bufVt;
        b->vt3d = &s_3dVt;
        b->vtFx = &s_fxVt;
        b->refs = 1;
    }
    return b;
}

static HRESULT STDMETHODCALLTYPE gCreate(IDirectSound8 *t, LPCDSBUFFERDESC d, LPDIRECTSOUNDBUFFER *out, LPUNKNOWN outer)
{
    const WAVEFORMATEX *wf = d->lpwfxFormat;
    BUF *b;
    (void)t, (void)outer;
    *out = NULL;
    if (d->dwFlags & DSBCAPS_PRIMARYBUFFER) {
        *out = (LPDIRECTSOUNDBUFFER)&s_prim;
        return DS_OK;
    }
    if (!wf || wf->wFormatTag != WAVE_FORMAT_PCM || (wf->nChannels != 1 && wf->nChannels != 2) ||
        (wf->wBitsPerSample != 8 && wf->wBitsPerSample != 16) || !d->dwBufferBytes)
        return DSERR_BADFORMAT;
    if ((d->dwFlags & DSBCAPS_CTRL3D) && wf->nChannels != 1)
        return DSERR_INVALIDPARAM;
    if ((d->dwFlags & DSBCAPS_CTRLFX) && (unsigned __int64)d->dwBufferBytes * 1000 < (unsigned __int64)wf->nAvgBytesPerSec * 150)
        return DSERR_BUFFERTOOSMALL;
    if (!(b = bufNew()) || !(b->staging = (unsigned char *)malloc(d->dwBufferBytes))) {
        free(b);
        return DSERR_OUTOFMEMORY;
    }
    b->is3d = (d->dwFlags & DSBCAPS_CTRL3D) != 0;
    b->flags = d->dwFlags;
    b->bytes = d->dwBufferBytes;
    b->wf = *wf;
    b->p3d.dwSize = sizeof(DS3DBUFFER);
    b->p3d.flMinDistance = 1.0f;
    b->p3d.flMaxDistance = 1e9f;
    b->p3d.dwInsideConeAngle = b->p3d.dwOutsideConeAngle = 360;
    *out = (LPDIRECTSOUNDBUFFER)b;
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE gCaps(IDirectSound8 *t, LPDSCAPS c) { (void)t, (void)c; return UNS; }

static HRESULT STDMETHODCALLTYPE gDup(IDirectSound8 *t, LPDIRECTSOUNDBUFFER src, LPDIRECTSOUNDBUFFER *out)
{
    BUF *s = (BUF *)src, *b;
    (void)t;
    *out = NULL;
    if (s && (s->flags & DSBCAPS_CTRLFX))
        return DSERR_INVALIDCALL;
    if (!s || !s->sm || !(b = bufNew()))
        return DSERR_GENERIC;
    b->is3d = s->is3d;
    b->flags = s->flags;
    b->bytes = s->bytes;
    b->wf = s->wf;
    b->p3d = s->p3d;
    if (!(b->sm = smDuplicate(s->sm))) {
        free(b);
        return DSERR_GENERIC;
    }
    *out = (LPDIRECTSOUNDBUFFER)b;
    return DS_OK;
}

static HRESULT STDMETHODCALLTYPE gCoop(IDirectSound8 *t, HWND w, DWORD l) { (void)t, (void)w, (void)l; return DS_OK; }
static HRESULT STDMETHODCALLTYPE gCompact(IDirectSound8 *t) { (void)t; return DS_OK; }
static HRESULT STDMETHODCALLTYPE gGetSpk(IDirectSound8 *t, LPDWORD v) { (void)t, (void)v; return UNS; }
static HRESULT STDMETHODCALLTYPE gSetSpk(IDirectSound8 *t, DWORD v) { (void)t, (void)v; return UNS; }
static HRESULT STDMETHODCALLTYPE gInit(IDirectSound8 *t, LPCGUID g) { (void)t, (void)g; return DS_OK; }
static HRESULT STDMETHODCALLTYPE gVerify(IDirectSound8 *t, LPDWORD v) { (void)t, (void)v; return UNS; }
static const struct IDirectSound8Vtbl s_devVt = {gQuery, gAdd, gRelease, gCreate, gCaps, gDup, gCoop, gCompact, gGetSpk, gSetSpk, gInit, gVerify};

HRESULT dsoftCreate(IDirectSound8 **out)
{
    *out = NULL;
    s_dev.vt = &s_devVt;
    s_prim.vt = &s_bufVt;
    s_prim.vt3d = &s_3dVt;
    s_prim.vtFx = &s_fxVt;
    s_prim.primary = 1;
    s_prim.flags = DSBCAPS_PRIMARYBUFFER | DSBCAPS_CTRLVOLUME;
    s_lis.vt = &s_lisVt;
    memset(&s_lis.l, 0, sizeof(s_lis.l));
    s_lis.l.dwSize = sizeof(DS3DLISTENER);
    s_lis.l.vOrientFront.z = 1.0f;
    s_lis.l.vOrientTop.y = 1.0f;
    s_lis.l.flDistanceFactor = s_lis.l.flRolloffFactor = s_lis.l.flDopplerFactor = 1.0f;
    smInit(48000);
    smSetMaster(0);
    s_cap = sndCapOn();
    if (s_cap ? !sndCapOpen() : !sndOutOpen())
        return DSERR_NODRIVER;
    s_dev.refs = 1;
    *out = (IDirectSound8 *)&s_dev;
    return DS_OK;
}
#else
typedef int sndWin32Only;           /* (no empty unit) */
#endif
