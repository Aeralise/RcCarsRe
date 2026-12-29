/* sndpriv.h - the sound layer's own structures (src\sound\snd.c), apart since 2026-12-29 so that the modern part
 * (sndfx.c, sndamb.c) can read them. The offsets are the original's. */
#ifndef SNDPRIV_H
#define SNDPRIV_H

#ifdef RCRE_PLAT_SDL
#include "dsmix.h"                  /* (SDL3 build) DirectSound's subset on the software mixer, sndmix.c */
#else
#include <mmreg.h>
#include <dsound.h>
#endif
#include "geom.h"
#include "frustum.h"
#include "snd.h"
#include "sndfx.h"

#define SND_WAVES 120              /* 0x4833e0: the driver's file count */
#define SND_CHANNELS 700            /* 0x14929bc */
#define SND_BUFFERS 6               /* 0x4960e0: the buffers of a file */
#define SND_LISTENERS 16            /* 0x4942b0 */

struct SNDWAVE {                    /* a sound file, loaded once (0x368 bytes in the original) */
    char name[0x40];                /* +0x000 */
    unsigned flags;                 /* +0x144 (8: a single buffer) */
    unsigned lengthMs;              /* +0x14c */
    unsigned bytesPerSec;           /* +0x150 */
    IDirectSoundBuffer *buf[SND_BUFFERS];   /* +0x154 (0x50 each): [0] the file's own, the others its duplicates */
    int used[SND_BUFFERS];          /* +0x334 */
    unsigned sig;                   /* rebuild only: the file it was read from (the live reload of the mods) */
    int ph;                         /* rebuild only: the file exists nowhere, the buffer is the placeholder sound
                                     * (src\modern\placeholder.c): one pass per start, no loop */
    int phLooped;                   /* rebuild only: a looping sound's placeholder has played its one pass */
    IDirectSound3DBuffer *b3d[SND_BUFFERS]; /* +0x154 + 0x48 of each buffer record: its 3D interface (file flag 0x10) */
    int is3d;                       /* rebuild only: the buffers were made with DSBCAPS_CTRL3D */
    int fxCap[SND_BUFFERS];         /* +0x154 + 0x50 * i, flag 0x10: the buffer was made with DSBCAPS_CTRLFX */
    IDirectSoundFXI3DL2Reverb8 *fx[SND_BUFFERS];    /* +0x154 + 0x4c of each buffer record: its reverb (NULL none) */
    LONG fxRoom[SND_BUFFERS];       /* rebuild only ([Restored] TunnelReverb's fade): the lRoom last set */
    unsigned char *fxPcm;           /* rebuild only: the PCM of an FX file, for its further buffers (no duplicates) */
    unsigned fxBytes;
    DWORD fxFlags;                  /* the FX buffers' DSBCAPS_* */
    WAVEFORMATEX fxWf;
    int fxTried;                    /* rebuild only: an FX buffer was asked for once (not made again) */
};

struct SNDCHAN {                    /* 0x4954e0's channel (0x160 + 8 bytes in the original) */
    int kind;                       /* +0x00 0 free, 1 point with cone, 2 point, 3 volume */
    unsigned flags;                 /* +0x04 SNDC_* */
    char name[0x40];                /* +0x08 the SNCH's name */
    float volume;                   /* +0x48 dB */
    float minDist, maxDist;         /* +0x4c / +0x50 */
    PRISM prism;                    /* +0x54 kind 3: the volume (0x2b dwords; kind 1 keeps its cone here) */
    float pos[3];                   /* +0x100 */
    float vel[3];                   /* +0x10c */
    float dir[3];                   /* +0x118 the cone's direction; the software pan's source - listener */
    int n;                          /* +0x124 sounds */
    SNDENTRY *e;                    /* +0x128 */
    int curIndex;                   /* +0x12c the one playing, -1 */
    SNDENTRY *cur;                  /* +0x130 NULL: silent */
    IDirectSoundBuffer *buf;        /* +0x134 the buffer in use (NULL while inaudible) */
    float lastVol;                  /* +0x138 the volume last set */
    float att;                      /* +0x13c the distance's attenuation, dB */
    float pan;                      /* +0x140 */
    unsigned end;                   /* +0x144 ms */
    unsigned elapsed;               /* +0x148 ms */
    unsigned bytePos;               /* +0x14c */
    unsigned pause;                 /* +0x150 */
    float dist;                     /* +0x158 to the nearest listener */
    int fx;                         /* +0x154 the FX preset (0x494190), -1 none */
    int pending;                    /* +0x15c the sound to play when the current one ends, -1 */
    void *bone;                     /* +0x160 an object channel's node (0x483d60), NULL */
    int slot;                       /* rebuild only: its place in s_chan */
    int ambient;                    /* rebuild only (modern Lua rc.levelAmbient): a level's ambience channel */
    DWORD phLast;                   /* rebuild only: the time of its last request of a placeholder (0: none) */
    int fxKeep;                     /* rebuild only ([Restored] TunnelReverb): the preset kept on its buffers, -1 */
    float fxWet;                    /* rebuild only (the same): the reverb's level 0 .. 1, faded towards the request */
    SFXSRC sx;                      /* rebuild only (the [Sound] keys): the source as sndfx.c treats it */
    float clockLeft;                /* rebuild only (SoundVariety): the clock's fraction of a ms */
    struct { int index; float k; DWORD at, ms; } tap[2];    /* rebuild only (PadSpeaker): armed, ms 0: not */
};

#define SNDC_AUTOPLAY   0x00000001
#define SNDC_2D         0x00000002
#define SNDC_INPAUSE    0x00000004
#define SNDC_FX         0x00000008
#define SNDC_USED       0x01000000
#define SNDC_MUTED      0x02000000  /* by chn.ini */
#define SNDC_FXSET      0x04000000  /* 0x494190: a preset is asked for (+0x154) */
#define SNDC_OWNFILES   0x10000000

const SNDWAVE *sndWaves(void);

#endif
