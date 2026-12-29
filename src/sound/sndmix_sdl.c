/* The SDL3 audio device of the software mixer (new code, not in the original; 2026-11-17; include\sndmix.h): the
 * default playback device as an SDL audio stream of 48 kHz stereo float, its callback filling the stream from
 * smMix. SDL calls the callback with the stream locked; the mixer's other calls take the same lock (smSetLock). */
#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include "sndmix.h"
#include "plat.h"

#ifdef _WIN32
void __cdecl logMsg(const char *fmt, ...);
#else
void logMsg(const char *fmt, ...);
#endif

#define SM_RATE 48000
#define SM_BLOCK 512

static SDL_AudioStream *s_stream;

/* rebuild only, a test aid (added 2026-11-17 for the tunnel reverb's check): RCCARSRE_SNDWAV=<file.wav> writes the
 * mixer's output (16-bit 48 kHz stereo) to that file as it is played, at most 10 minutes; the header is brought up
 * to date about once a second, so the file is valid even when the game is ended hard */
static FILE *s_wav;
static unsigned s_wavFrames, s_wavHdr;

static void wavPut32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v, p[1] = (unsigned char)(v >> 8), p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

static void wavHeader(void)
{
    unsigned char h[44] = {'R', 'I', 'F', 'F', 0, 0, 0, 0, 'W', 'A', 'V', 'E', 'f', 'm', 't', ' ', 16, 0, 0, 0, 1, 0,
                           2, 0, 0, 0, 0, 0, 0, 0, 0, 0, 4, 0, 16, 0, 'd', 'a', 't', 'a', 0, 0, 0, 0};
    long at;
    if (!s_wav)
        return;
    wavPut32(h + 4, 36 + s_wavFrames * 4);
    wavPut32(h + 24, SM_RATE);
    wavPut32(h + 28, SM_RATE * 4);
    wavPut32(h + 40, s_wavFrames * 4);
    at = ftell(s_wav);
    fseek(s_wav, 0, SEEK_SET);
    fwrite(h, 1, sizeof(h), s_wav);
    fseek(s_wav, at > 44 ? at : 44, SEEK_SET);
    fflush(s_wav);
}

static void wavWrite(const float *buf, int frames)
{
    short pcm[SM_BLOCK * 2];
    int i;
    if (!s_wav || s_wavFrames >= SM_RATE * 600u)
        return;
    for (i = 0; i < frames * 2; i++) {
        float v = buf[i] * 32767.0f;
        pcm[i] = (short)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : v);
    }
    fwrite(pcm, 4, (size_t)frames, s_wav);
    s_wavFrames += (unsigned)frames;
    if (s_wavFrames - s_wavHdr >= SM_RATE) {
        s_wavHdr = s_wavFrames;
        wavHeader();
    }
}

static void lockStream(void)
{
    const char *prev = g_platStage; /* (the Linux stall reports: a wait for the audio thread shows as this stage) */
    PLAT_STAGE("sound: waiting for the mixer's stream lock");
    SDL_LockAudioStream(s_stream);
    PLAT_STAGE(prev);
}

static void unlockStream(void)
{
    SDL_UnlockAudioStream(s_stream);
}

static void SDLCALL feed(void *user, SDL_AudioStream *stream, int additional, int total)
{
    float buf[SM_BLOCK * 2];
    int frames = additional / (int)sizeof(float) / 2;
    (void)user;
    (void)total;
    while (frames > 0) {
        int n = frames > SM_BLOCK ? SM_BLOCK : frames;
        smMix(buf, n);
        wavWrite(buf, n);
        SDL_PutAudioStreamData(stream, buf, n * 2 * (int)sizeof(float));
        frames -= n;
    }
}

int smSdlOpen(void)
{
    SDL_AudioSpec spec;
    if (s_stream)
        return 1;
    if (!SDL_InitSubSystem(SDL_INIT_AUDIO)) {
        logMsg("sndmix: SDL audio can't start: %s", SDL_GetError());
        return 0;
    }
    spec.format = SDL_AUDIO_F32;
    spec.channels = 2;
    spec.freq = SM_RATE;
    s_stream = SDL_OpenAudioDeviceStream(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, &spec, feed, NULL);
    if (!s_stream) {
        logMsg("sndmix: no playback device: %s", SDL_GetError());
        SDL_QuitSubSystem(SDL_INIT_AUDIO);
        return 0;
    }
    smInit(SM_RATE);
    smSetLock(lockStream, unlockStream);
    if (getenv("RCCARSRE_SNDWAV") && (s_wav = fopen(getenv("RCCARSRE_SNDWAV"), "wb")) != NULL) {
        s_wavFrames = s_wavHdr = 0;
        wavHeader();
        logMsg("sndmix: the output is written to %s (RCCARSRE_SNDWAV)", getenv("RCCARSRE_SNDWAV"));
    }
    SDL_ResumeAudioStreamDevice(s_stream);
    logMsg("sndmix: SDL audio driver %s, 48000 Hz stereo float", SDL_GetCurrentAudioDriver());
    return 1;
}

void smSdlClose(void)
{
    if (!s_stream)
        return;
    SDL_PauseAudioStreamDevice(s_stream);
    smTerm();
    SDL_DestroyAudioStream(s_stream);
    s_stream = NULL;
    if (s_wav) {
        wavHeader();
        fclose(s_wav);
        s_wav = NULL;
    }
    SDL_QuitSubSystem(SDL_INIT_AUDIO);
}
