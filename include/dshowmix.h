/* dshowmix.h - the DirectShow subset src\sound\music.c calls, on dr_mp3 and an SDL3 audio stream (new code, not in
 * the original; 2026-11-17, _re\research\reimpl\linux.md 9). Included by music.c instead of dshow.h in the SDL3 build
 * (RCRE_PLAT_SDL); the Win32 build keeps DirectShow. As dsmix.h does for DirectSound, the names, units and results
 * are DirectShow's for what music.c uses, so music.c stays one source:
 *   - CoCreateInstance(CLSID_FilterGraph) makes the player (src\sound\musmix.c); every interface music.c asks for
 *     (IGraphBuilder, IMediaControl, IMediaSeeking, IMediaEventEx, IBasicAudio, the source filter, its pin) is that
 *     one object, reference counted;
 *   - the source filter is the MP3 file read into memory and decoded by dr_mp3 while it plays (a stream of its own on
 *     the default playback device, stereo float at the file's rate; SDL converts);
 *   - times in 100 ns units (TIME_FORMAT_MEDIA_TIME), the volume in 1/100 dB (-10000 silent), EC_COMPLETE when the
 *     play position reaches the stop position;
 *   - IMediaControl_Stop keeps the position (hypothesis, linux.md 9: DirectShow's file playback was not measured).
 * The end-of-track thread waits with dsmWaitEvent instead of the event handle (music.c, RCRE_PLAT_SDL). */
#ifndef DSHOWMIX_H
#define DSHOWMIX_H

#include <stdint.h>

typedef struct DSMPLAYER DSMPLAYER;
#ifndef _WIN32
typedef DSMPLAYER IUnknown;           /* (Windows has its own; IUnknown_Release casts) */
#endif
typedef DSMPLAYER IGraphBuilder, IMediaControl, IMediaSeeking, IMediaEventEx, IBasicAudio, IBaseFilter,
    IPin, IEnumFilters;
typedef long long REFERENCE_TIME;
typedef intptr_t OAEVENT;

#define CLSCTX_INPROC_SERVER 1
#define EC_COMPLETE 0x01
#define AM_SEEKING_NoPositioning 0
#define AM_SEEKING_AbsolutePositioning 1

/* interface ids: only their addresses matter */
#define CLSID_FilterGraph dsm_CLSID_FilterGraph    /* (own names: the intro's DirectShow keeps strmiids' ones) */
#define IID_IGraphBuilder dsm_IID_IGraphBuilder
#define IID_IMediaControl dsm_IID_IMediaControl
#define IID_IMediaSeeking dsm_IID_IMediaSeeking
#define IID_IMediaEventEx dsm_IID_IMediaEventEx
#define IID_IBasicAudio dsm_IID_IBasicAudio
#define TIME_FORMAT_MEDIA_TIME dsm_TIME_FORMAT_MEDIA_TIME
extern const int CLSID_FilterGraph, IID_IGraphBuilder, IID_IMediaControl, IID_IMediaSeeking, IID_IMediaEventEx,
    IID_IBasicAudio, TIME_FORMAT_MEDIA_TIME;

HRESULT dsmCoCreateInstance(const int *clsid, void *outer, int ctx, const int *iid, void **out);
#define CoCreateInstance dsmCoCreateInstance    /* (include windows.h first: its own declaration stays apart) */
unsigned long dsmRelease(DSMPLAYER *p);
HRESULT dsmQuery(DSMPLAYER *p, const int *iid, void **out);
HRESULT dsmAddSourceFile(DSMPLAYER *g, const char *path, IBaseFilter **out);    /* (AddSourceFilter, narrow path) */
HRESULT dsmEnumFilters(DSMPLAYER *g, IEnumFilters **out);
HRESULT dsmEnumNext(DSMPLAYER *e, ULONG n, IBaseFilter **f, ULONG *got);
HRESULT dsmRemoveFilter(DSMPLAYER *g, IBaseFilter *f);
HRESULT dsmFindPin(DSMPLAYER *f, const void *name, IPin **out);
HRESULT dsmRender(DSMPLAYER *g, IPin *pin);
HRESULT dsmRun(DSMPLAYER *p);
HRESULT dsmStop(DSMPLAYER *p);
HRESULT dsmPause(DSMPLAYER *p);
HRESULT dsmPutVolume(DSMPLAYER *p, long centiDb);
HRESULT dsmGetDuration(DSMPLAYER *p, long long *dur);
HRESULT dsmGetCurrentPosition(DSMPLAYER *p, long long *cur);
HRESULT dsmSetPositions(DSMPLAYER *p, long long *cur, unsigned curFlags, long long *stop, unsigned stopFlags);
HRESULT dsmGetEvent(DSMPLAYER *p, long *code, intptr_t *p1, intptr_t *p2, long ms);
int dsmWaitEvent(DSMPLAYER *p, unsigned ms);    /* an event is waiting (the thread's WaitForSingleObject) */

#define IUnknown_Release(p) dsmRelease((DSMPLAYER *)(p))
#define IGraphBuilder_QueryInterface(p, iid, out) dsmQuery(p, iid, out)
#define IGraphBuilder_EnumFilters(p, out) dsmEnumFilters(p, out)
#define IGraphBuilder_RemoveFilter(p, f) dsmRemoveFilter(p, f)
#define IGraphBuilder_Render(p, pin) dsmRender(p, pin)
#define IEnumFilters_Next(e, n, f, got) dsmEnumNext(e, n, f, got)
#define IEnumFilters_Release(e) dsmRelease(e)
#define IBaseFilter_Release(f) dsmRelease(f)
#define IBaseFilter_FindPin(f, name, out) dsmFindPin(f, name, out)
#define IMediaControl_Run(p) dsmRun(p)
#define IMediaControl_Stop(p) dsmStop(p)
#define IMediaControl_Pause(p) dsmPause(p)
#define IBasicAudio_put_Volume(p, v) dsmPutVolume(p, v)
#define IMediaSeeking_SetTimeFormat(p, f) ((void)(f), (HRESULT)0)
#define IMediaSeeking_GetDuration(p, d) dsmGetDuration(p, d)
#define IMediaSeeking_GetCurrentPosition(p, c) dsmGetCurrentPosition(p, c)
#define IMediaSeeking_SetPositions(p, c, cf, s, sf) dsmSetPositions(p, c, cf, s, sf)
#define IMediaEventEx_GetEventHandle(p, h) (*(h) = (OAEVENT)(intptr_t)(p), (HRESULT)0)
#define IMediaEventEx_GetEvent(p, c, p1, p2, ms) dsmGetEvent(p, c, p1, p2, ms)
#define IMediaEventEx_FreeEventParams(p, c, p1, p2) ((HRESULT)0)

#endif
