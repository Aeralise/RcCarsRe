/* The software sound mixer for the SDL3 / Linux build (new code, not in the original; 2026-11-17, phase 2 of the
 * Linux plan, _re\research\reimpl\linux.md "Audio"). It plays the role DirectSound 8 plays for src\sound\snd.c: the
 * subset of IDirectSoundBuffer / IDirectSound3DBuffer / IDirectSound3DListener the game's "snd8" layer calls, with
 * DirectSound's units (volume and pan in 1/100 dB, positions in the game's units with distance factor 1, deferred
 * 3D settings committed together). The mixing (smMix) is called from the audio device's thread; the SDL glue
 * (smSdlOpen, src\sound\sndmix_sdl.c) holds the device stream's lock around every other call.
 *
 * Status: the core and an offline test (tools\sndmixtest.c) exist; snd.c is NOT wired to it yet (the Win32 builds
 * keep DirectSound). The 3D rules are DirectSound's documented ones where documented (inverse distance clamped to
 * min / max with the rolloff factor, MUTE3DATMAXDISTANCE, Doppler with the listener's speed of sound); the stereo
 * pan of a 3D source is an equal-power approximation (DirectSound's own software 3D pan is not documented). */
#ifndef SNDMIX_H
#define SNDMIX_H

typedef struct SMBUF SMBUF;

#define SM_VOLUME_MIN (-10000)      /* DSBVOLUME_MIN: silence */
#define SM_MODE_NORMAL 0            /* DS3DMODE_NORMAL: a place in the world */
#define SM_MODE_HEADRELATIVE 1      /* DS3DMODE_HEADRELATIVE (not used by the game) */
#define SM_MODE_DISABLE 2           /* DS3DMODE_DISABLE: 3D off, played as a 2D sound */

int smInit(int rate);                               /* the output rate (stereo float); 1 = ok */
void smTerm(void);
void smSetLock(void (*lock)(void), void (*unlock)(void));   /* the audio thread's lock (the SDL glue's) */

/* buffers: PCM 8 / 16 bit, mono / stereo, any rate; is3d: a 3D buffer (mono, DSBCAPS_CTRL3D, muted beyond its
 * maximum distance: DSBCAPS_MUTE3DATMAXDISTANCE) */
SMBUF *smCreate(const void *pcm, unsigned bytes, int channels, int bits, int rate, int is3d);
SMBUF *smDuplicate(SMBUF *b);                       /* DuplicateSoundBuffer: the same PCM, its own voice */
void smRelease(SMBUF *b);
void smPlay(SMBUF *b, int loop);                    /* Play(0, 0, loop ? DSBPLAY_LOOPING : 0) */
void smStop(SMBUF *b);
int smPlaying(const SMBUF *b);                      /* GetStatus & DSBSTATUS_PLAYING */
void smSetPosition(SMBUF *b, unsigned byte);        /* SetCurrentPosition */
unsigned smGetPosition(const SMBUF *b);
void smSetVolume(SMBUF *b, int centiDb);            /* SetVolume: -10000 .. 0 */
int smGetVolume(const SMBUF *b);
void smSetPan(SMBUF *b, int centiDb);               /* SetPan: -10000 (left) .. 10000 (right) */
int smGetPan(const SMBUF *b);
void smSetFrequency(SMBUF *b, int hz);              /* SetFrequency (0: the file's rate) */

/* 3D (deferred: kept until smCommit, as DS3D_DEFERRED) */
void sm3DMode(SMBUF *b, int mode, int deferred);
void sm3DDistances(SMBUF *b, float minDist, float maxDist, int deferred);
void sm3DPosition(SMBUF *b, const float pos[3], int deferred);
void sm3DVelocity(SMBUF *b, const float vel[3], int deferred);
void smListener(const float pos[3], const float front[3], const float top[3], const float vel[3], int deferred);
void smListenerFactors(float rolloff, float distance, float doppler);  /* 0x4833e0: rolloff 0.25, distance 1 */
void smCommit(void);                                /* CommitDeferredSettings */
void smSetMaster(int centiDb);                      /* the primary buffer's volume */

/* the I3DL2 reverb (added 2026-11-17 for the restored tunnel reverb, [Restored] TunnelReverb; DirectSound's
 * DSFXI3DL2Reverb on a buffer made with DSBCAPS_CTRLFX). The layout is DSFXI3DL2Reverb's. A buffer with a reverb sends
 * its mixed signal, times the gain of its lRoom (ramped over one block, so a fade by lRoom does not click), to one
 * shared reverb (early reflections + a Schroeder / Freeverb style late part, sndmix.c) whose other parameters are the
 * ones last set; its output is added to the dry mix. NULL: the buffer's send ends (the tail rings out). */
typedef struct SMREVERB {
    int room, roomHF;
    float roomRolloff, decayTime, decayHFRatio;
    int reflections;
    float reflectionsDelay;
    int reverb;
    float reverbDelay, diffusion, density, hfReference;
} SMREVERB;
void smSetReverb(SMBUF *b, const SMREVERB *p);
/* the same reverb alone (the Win32 build's fallback without DirectSound's I3DL2 DMO, src\sound\snd.c): frames of a
 * mono send in, its stereo output (the reverb only) in out; p->room scales the send */
void smReverbProcess(const SMREVERB *p, const float *send, float *out, int frames);

/* the mixing: frames of interleaved stereo float added into out (out is cleared first) */
void smMix(float *out, int frames);

/* the gains the mixer uses (for the tests): 1/100 dB -> linear; a 3D source's distance gain */
float smDbGain(int centiDb);
float smDistanceGain(float dist, float minDist, float maxDist, float rolloff, int muteAtMax);

/* src\sound\sndmix_sdl.c: the default playback device through an SDL audio stream (48 kHz stereo float) */
int smSdlOpen(void);
void smSdlClose(void);

/* ---- the extended mixing (new 2026-12-29, the [Sound] keys; research\reimpl\sound_modern.md) ----
 * Off (the default), smMix is the plain DirectSound-like mix above, unchanged. On (smXEnable), the same voices also
 * get a gain, a pitch, a low-pass, sends and a bus of their own (SMX), generated voices (smCreateGen), a room (a
 * feedback delay network with up to four discrete echoes), ducking and a look-ahead limiter, and with headphones a
 * small head model for the 3D voices. Every parameter glides over a block: nothing here can click. */
enum { SMB_FX, SMB_ENGINE, SMB_IMPACT, SMB_MSG, SMB_AMB, SMB_BUSES };   /* SMB_BUSES: the room's stem */

#define SMX_OPEN 20000.0f           /* a cutoff from here on: no low-pass */

typedef struct SMX {                /* a voice's own settings */
    float gain;                     /* linear, on top of the volume (1) */
    float pitch;                    /* on top of the rate (1) */
    float cutoff;                   /* Hz, 12 dB / octave; SMX_OPEN none */
    float send;                     /* into the room, linear (0) */
    float echo;                     /* into the discrete echoes, linear (0) */
    int bus;                        /* SMB_* */
    int dry;                        /* 1: never muffled by the listener's own filter (messages, menus) */
} SMX;

#define SM_ECHOES 4
typedef struct SMROOM {
    float decay;                    /* s to -60 dB */
    float hfRatio;                  /* the decay at 5 kHz against that (0.1 .. 1) */
    float preDelay;                 /* s */
    float level;                    /* the room's output, linear */
    struct {
        float delay, gain, pan, cutoff;     /* s, linear, -1 .. 1, Hz; gain 0: none */
    } echo[SM_ECHOES];
} SMROOM;

typedef void (*SMGEN)(void *ctx, float *mono, int frames);  /* adds nothing: writes frames samples (48 kHz) */

typedef struct SMSTATS {            /* since the last call */
    float peakIn, peakOut;          /* before / after the limiter */
    float limitDb, duckDb;          /* the deepest reduction */
    int voices, culled;             /* the most at once */
    double seconds, cost;           /* sound mixed, time spent mixing it (when a clock was given) */
} SMSTATS;

void smXEnable(int on);
int smXOn(void);
/* ownDoppler: SMX.pitch holds it; mix: ducking + limiter; limit: the limiter without the ducking */
void smXOptions(int ownDoppler, int mix, int headphones, int limit);
void smXDefaults(SMX *x);
void smXSet(SMBUF *b, const SMX *x, int now);   /* now: at once (a voice about to start), else it glides */
void smXRoom(const SMROOM *r);
void smXListener(float cutoff, float gain);     /* everything but the dry voices (under water, in snow) */
float smXDuckDb(void);                          /* the ducking now, dB <= 0 (the music follows a part of it) */
SMBUF *smCreateGen(SMGEN gen, void *ctx, int is3d);     /* a generated voice; it plays until smStop */
void smXStats(SMSTATS *s);
void smXClock(double (*seconds)(void));
void smXStems(void (*stem)(int bus, const float *stereo, int frames));     /* a test aid: each bus before the limiter */

/* src\sound\sndcap.c: the capture sink (test aid RCCARSRE_SNDCAP=<file.wav>): no device is opened; the game's frame
 * pulls the mix by its own frame time into the file. */
int sndCapOn(void);
int sndCapOpen(void);
void sndCapPump(float dt);
unsigned sndCapClock(void);                     /* ms of game time, in place of the wall clock */
void sndCapClose(void);

#ifdef _WIN32
/* src\sound\sndout.c (Win32): the default device through WASAPI (shared, event driven), smMix in its own thread */
int sndOutOpen(void);
void sndOutClose(void);
int sndOutVolume(float gain);                   /* the process session's volume = DirectSound's primary volume */
#endif

#endif
