/* The music player of the SDL3 / Linux build (new code, not in the original; 2026-11-17; include\dshowmix.h): the
 * DirectShow subset music.c calls, on dr_mp3 (third_party\dr_libs, public domain / MIT-0) and an SDL3 audio stream.
 * One player object stands for the graph and all its interfaces. The MP3 file is read into memory when it becomes
 * the source filter and decoded in the stream's callback; positions are kept in PCM frames and given in 100 ns
 * units. The callback runs with the stream locked; every other call takes the same lock. */
#ifdef _WIN32
#include <windows.h>
#endif
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#define DR_MP3_IMPLEMENTATION
#include "dr_mp3.h"
#ifndef _WIN32
#include "windows.h"
#endif
#include "plat.h"
#include "dshowmix.h"

#ifdef _WIN32
void __cdecl logMsg(const char *fmt, ...);
#else
void logMsg(const char *fmt, ...);
#endif

const int CLSID_FilterGraph = 1, IID_IGraphBuilder = 2, IID_IMediaControl = 3, IID_IMediaSeeking = 4,
          IID_IMediaEventEx = 5, IID_IBasicAudio = 6, TIME_FORMAT_MEDIA_TIME = 7;

#define E_FAIL_ ((HRESULT)0x80004005L)
#define E_NOTIMPL_ ((HRESULT)0x80004001L)

struct DSMPLAYER {
    int refs;
    SDL_AudioStream *stream;
    unsigned char *file;            /* the MP3 file (NULL: no source filter) */
    size_t fileSize;
    drmp3 mp3;
    int open;                       /* mp3 initialised */
    unsigned long long frames, pos, stop;   /* in PCM frames */
    int running, complete, enumDone;
    float gain;
};

static DSMPLAYER *s_player;

static void lockP(DSMPLAYER *p)
{
    if (p->stream)
        SDL_LockAudioStream(p->stream);
}

static void unlockP(DSMPLAYER *p)
{
    if (p->stream)
        SDL_UnlockAudioStream(p->stream);
}

static long long toTime(const DSMPLAYER *p, unsigned long long frames)
{
    return p->open && p->mp3.sampleRate ? (long long)(frames * 10000000ull / p->mp3.sampleRate) : 0;
}

static unsigned long long toFrames(const DSMPLAYER *p, long long t)
{
    return p->open && t > 0 ? (unsigned long long)t * p->mp3.sampleRate / 10000000ull : 0;
}

static void SDLCALL feed(void *user, SDL_AudioStream *stream, int additional, int total)
{
    DSMPLAYER *p = (DSMPLAYER *)user;
    float buf[1024 * 2];
    (void)total;
    if (!p->open || !p->running || additional <= 0)
        return;
    while (additional > 0 && p->pos < p->stop) {
        unsigned long long want = (unsigned long long)additional / (sizeof(float) * p->mp3.channels) + 1, got;
        if (want > 1024)
            want = 1024;
        if (want > p->stop - p->pos)
            want = p->stop - p->pos;
        got = drmp3_read_pcm_frames_f32(&p->mp3, want, buf);
        if (!got) {
            p->pos = p->stop;       /* (the decoder ended before the counted frames) */
            break;
        }
        SDL_PutAudioStreamData(stream, buf, (int)(got * p->mp3.channels * sizeof(float)));
        p->pos += got;
        additional -= (int)(got * p->mp3.channels * sizeof(float));
    }
    if (p->pos >= p->stop && !p->complete) {
        p->complete = 1;            /* EC_COMPLETE (the stream plays out what it has) */
        p->running = 0;
    }
}

static void closeFile(DSMPLAYER *p)
{
    if (p->stream) {
        SDL_DestroyAudioStream(p->stream);
        p->stream = NULL;
    }
    if (p->open)
        drmp3_uninit(&p->mp3);
    p->open = 0;
    free(p->file);
    p->file = NULL;
    p->running = p->complete = 0;
    p->pos = p->stop = p->frames = 0;
}

HRESULT dsmCoCreateInstance(const int *clsid, void *outer, int ctx, const int *iid, void **out)
{
    (void)outer, (void)ctx, (void)iid;
    *out = NULL;
    if (clsid != &CLSID_FilterGraph)
        return E_NOTIMPL_;
    if (!SDL_WasInit(SDL_INIT_AUDIO) && !SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        logMsg("music: SDL audio can't start: %s", SDL_GetError());
        return E_FAIL_;
    }
    if (!s_player) {
        s_player = (DSMPLAYER *)calloc(1, sizeof(DSMPLAYER));
        if (!s_player)
            return E_FAIL_;
        s_player->gain = 1.0f;
    }
    s_player->refs++;
    *out = s_player;
    return 0;
}

unsigned long dsmRelease(DSMPLAYER *p)
{
    if (!p || p->refs <= 0)
        return 0;
    if (--p->refs == 0) {
        closeFile(p);
        if (p == s_player)
            s_player = NULL;
        free(p);
        return 0;
    }
    return (unsigned long)p->refs;
}

HRESULT dsmQuery(DSMPLAYER *p, const int *iid, void **out)
{
    (void)iid;
    p->refs++;
    *out = p;
    return 0;
}

HRESULT dsmAddSourceFile(DSMPLAYER *g, const char *path, IBaseFilter **out)
{
    FILE *f;
    long n;
    *out = NULL;
    closeFile(g);
    f = platFopen(path, "rb");
    if (!f)
        return E_FAIL_;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    g->file = n > 0 ? (unsigned char *)malloc((size_t)n) : NULL;
    if (!g->file || fread(g->file, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        free(g->file);
        g->file = NULL;
        return E_FAIL_;
    }
    fclose(f);
    g->fileSize = (size_t)n;
    if (!drmp3_init_memory(&g->mp3, g->file, g->fileSize, NULL)) {
        free(g->file);
        g->file = NULL;
        logMsg("music: %s is not an MP3 dr_mp3 can read", path);
        return E_FAIL_;
    }
    g->open = 1;
    g->frames = drmp3_get_pcm_frame_count(&g->mp3);
    drmp3_seek_to_pcm_frame(&g->mp3, 0);
    g->pos = 0;
    g->stop = g->frames;
    g->refs++;
    *out = g;
    logMsg("music (dr_mp3): %s: %u Hz, %u ch, %.1f s", path, (unsigned)g->mp3.sampleRate, (unsigned)g->mp3.channels,
           g->mp3.sampleRate ? (double)g->frames / g->mp3.sampleRate : 0.0);
    return 0;
}

HRESULT dsmEnumFilters(DSMPLAYER *g, IEnumFilters **out)
{
    g->enumDone = 0;
    g->refs++;
    *out = g;
    return 0;
}

HRESULT dsmEnumNext(DSMPLAYER *e, ULONG n, IBaseFilter **f, ULONG *got)
{
    (void)n;
    *got = 0;
    if (e->enumDone || !e->file)
        return 1;                   /* S_FALSE */
    e->enumDone = 1;
    e->refs++;
    *f = e;
    *got = 1;
    return 0;
}

HRESULT dsmRemoveFilter(DSMPLAYER *g, IBaseFilter *f)
{
    (void)f;
    closeFile(g);
    return 0;
}

HRESULT dsmFindPin(DSMPLAYER *f, const void *name, IPin **out)
{
    (void)name;
    *out = NULL;
    if (!f->open)
        return E_FAIL_;
    f->refs++;
    *out = f;
    return 0;
}

/* the output rendered: the stream to the default device, stereo / mono float at the file's rate */
HRESULT dsmRender(DSMPLAYER *g, IPin *pin)
{
    SDL_AudioSpec spec;
    (void)pin;
    if (!g->open)
        return E_FAIL_;
    if (g->stream)
        SDL_DestroyAudioStream(g->stream);
    spec.format = SDL_AUDIO_F32;
    spec.channels = (int)g->mp3.channels;
    spec.freq = (int)g->mp3.sampleRate;
    g->stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed, g);
    if (!g->stream) {
        logMsg("music: no playback device: %s", SDL_GetError());
        return E_FAIL_;
    }
    SDL_SetAudioStreamGain(g->stream, g->gain);
    return 0;
}

HRESULT dsmRun(DSMPLAYER *p)
{
    if (!p->stream)
        return E_FAIL_;
    lockP(p);
    p->running = p->pos < p->stop;
    unlockP(p);
    SDL_ResumeAudioStreamDevice(p->stream);
    return 0;
}

HRESULT dsmStop(DSMPLAYER *p)
{
    if (!p->stream)
        return 0;
    lockP(p);
    if (p->running)
        logMsg("music (dr_mp3): stopped at %.2f s", p->mp3.sampleRate ? (double)p->pos / p->mp3.sampleRate : 0.0);
    p->running = 0;
    SDL_ClearAudioStream(p->stream);
    unlockP(p);
    SDL_PauseAudioStreamDevice(p->stream);
    return 0;
}

HRESULT dsmPause(DSMPLAYER *p)
{
    if (p->stream)
        SDL_PauseAudioStreamDevice(p->stream);
    return 0;
}

HRESULT dsmPutVolume(DSMPLAYER *p, long centiDb)
{
    p->gain = centiDb <= -10000 ? 0.0f : SDL_powf(10.0f, (float)centiDb / 2000.0f);
    if (p->stream)
        SDL_SetAudioStreamGain(p->stream, p->gain);
    return 0;
}

HRESULT dsmGetDuration(DSMPLAYER *p, long long *dur)
{
    if (!p->open)
        return E_FAIL_;
    *dur = toTime(p, p->frames);
    return 0;
}

HRESULT dsmGetCurrentPosition(DSMPLAYER *p, long long *cur)
{
    if (!p->open)
        return E_FAIL_;
    lockP(p);
    *cur = toTime(p, p->pos);
    unlockP(p);
    return 0;
}

HRESULT dsmSetPositions(DSMPLAYER *p, long long *cur, unsigned curFlags, long long *stop, unsigned stopFlags)
{
    if (!p->open)
        return E_FAIL_;
    lockP(p);
    if (cur && curFlags == AM_SEEKING_AbsolutePositioning) {
        p->pos = toFrames(p, *cur);
        if (p->pos > p->frames)
            p->pos = p->frames;
        drmp3_seek_to_pcm_frame(&p->mp3, p->pos);
        if (p->stream)
            SDL_ClearAudioStream(p->stream);
        p->complete = 0;
        if (p->stream && !SDL_AudioStreamDevicePaused(p->stream))
            p->running = 1;         /* (a seek while running goes on: the "again" of the end-of-track thread) */
    }
    if (stop && stopFlags == AM_SEEKING_AbsolutePositioning) {
        p->stop = toFrames(p, *stop);
        if (p->stop > p->frames)
            p->stop = p->frames;
    }
    unlockP(p);
    return 0;
}

HRESULT dsmGetEvent(DSMPLAYER *p, long *code, intptr_t *p1, intptr_t *p2, long ms)
{
    int c;
    (void)ms;
    lockP(p);
    c = p->complete == 1;
    if (c)
        p->complete = 2;            /* (reported once) */
    unlockP(p);
    if (!c)
        return 1;                   /* (E_ABORT in DirectShow: no event; music.c's loop takes S_OK only) */
    *code = EC_COMPLETE;
    *p1 = *p2 = 0;
    return 0;
}

int dsmWaitEvent(DSMPLAYER *p, unsigned ms)
{
    unsigned waited = 0;
    while (waited < ms) {
        int c;
        if (!p)
            return 0;
        lockP(p);
        c = p->complete == 1;
        unlockP(p);
        if (c)
            return 1;
        platSleep(20);
        waited += 20;
    }
    return 0;
}
