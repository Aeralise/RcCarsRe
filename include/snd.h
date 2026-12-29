/* Sound effects (src\sound\snd.c): the driver and the channels of the database's SNCH objects. */
#ifndef SND_H
#define SND_H

#include "mod.h"

typedef struct SNDCHAN SNDCHAN;
typedef struct SNDWAVE SNDWAVE;

typedef struct SNDENTRY {           /* a channel's sound (0x24 + 0x10 bytes in the original, 0x4956d0) */
    SNDWAVE *file;                  /* +0x00 the file's record (NULL: not loaded) */
    unsigned flags;                 /* +0x04 SNDE_* */
    int loops;                      /* +0x08 the loop count (0 with SNDE_LOOP: unlimited) */
    int pause;                      /* +0x0c ms before each loop */
    int start;                      /* +0x10 the start offset, ms (written by the game) */
    int fadeIn;                     /* +0x14 ms */
    int fadeOut;                    /* +0x18 ms (written by the game) */
    float volume;                   /* +0x1c dB (snd.ini; written by the game) */
    int next;                       /* +0x20 the following sound's index, -1 */
} SNDENTRY;

#define SNDE_2D                 0x002   /* SOND flag 0x08, or a 2D channel */
#define SNDE_DS3D               0x004   /* a DirectSound3D buffer (the 3D switch, a point channel) */
#define SNDE_LOOP               0x008   /* SOND flag 0x20: a looping buffer */
#define SNDE_NOT_FROM_SILENCE   0x010   /* SOND flag 0x4000 */
#define SNDE_NOT_OVER           0x020   /* SOND flag 0x100: not while another sound of the channel plays */
#define SNDE_QUEUED             0x040   /* SOND flag 0x800: starts when the current sound's pass ends */
#define SNDE_NO_RESTART         0x080   /* SOND flag 0x400: a request for the sound playing is ignored */
#define SNDE_CUT                0x200   /* SOND flag 0x10000: cuts the current sound (no fade-out) */

int sndInit(void);                                  /* 0x4833e0 (game event 10) */
void sndTerm(void);
void sndSettings(void);                             /* 0x4836e0 Use_Sound, SoundVolume */
void sndSetMaster(float dB);                        /* 0x495a60 */
int sndPrimarySetVolume(float dB);                  /* 0x4934c0 the master volume (the primary buffer) */
int sndPrimaryGetVolume(float *dB);                 /* 0x493510 */
int soundSettings(void);                            /* 0x4836e0 the effects' and the music's settings (sound.c) */
SNDCHAN *sndChannelCreate(MODOBJ *snch);            /* 0x4954e0 */
/* rebuild only (added cars' own sounds): the channels made while a map is set take a sound's file name from it */
void sndChannelNameMap(const char *(*map)(const char *name, void *ctx), void *ctx);
SNDCHAN *sndChannelCreateFx(MODOBJ *snch, int preset);  /* rebuild only ([Restored] TunnelReverb): 0x4954e0 as if
                                                     * the SNCH had flag 0x10, the reverb of preset kept and faded */
void sndChannelSetFx(SNDCHAN *ch, int preset);      /* 0x494190 the FX preset (-1 none; channels with flag 8 only) */
int sndChannelHasFx(SNDCHAN *ch);                   /* +0x04 & 8 */
void sndChannelDestroy(SNDCHAN *ch);                /* 0x495270 */
int sndChannelPlay(SNDCHAN *ch, int index);         /* 0x4944e0 (-1: stop) */
void sndChannelStopNow(SNDCHAN *ch);                /* 0x494720 */
int sndChannelPlaying(SNDCHAN *ch);                 /* 0x494750 */
int sndChannelIsPlaying(SNDCHAN *ch, int index);    /* 0x494770 */
int sndChannelCurrent(SNDCHAN *ch);                 /* +0x12c the sound playing, -1 */
SNDENTRY *sndChannelSound(SNDCHAN *ch, int index);  /* 0x495a40 */
int sndChannelCount(SNDCHAN *ch);                   /* +0x124 */
unsigned sndChannelElapsed(SNDCHAN *ch);            /* +0x148 the current sound's clock, ms */
void sndChannelSetVolume(SNDCHAN *ch, float dB);    /* +0x48 */
void sndChannelSetPos(SNDCHAN *ch, const float *pos, const float *vel, const float *dir);   /* 0x4947b0 */
/* rebuild only (modern PadSpeaker): when ch starts its sound index within ms, player's pad gets it too (strength k) */
void sndChannelTap(SNDCHAN *ch, int index, int player, float k, int ms);
const char *sndChannelName(SNDCHAN *ch);            /* +0x08 */
int sndChannelKind(SNDCHAN *ch);                    /* +0x00: 1 point with cone, 2 point, 3 volume */
void sndChannelSetBone(SNDCHAN *ch, void *node);    /* +0x160 (0x483d60) */
int sndRunning(void);                               /* 0x495950 / 0x14823a8: the driver runs */
float sndChannelMaxDist(SNDCHAN *ch);               /* +0x50 (rebuild only: the log) */
float sndChannelDist(SNDCHAN *ch);                  /* +0x158 (rebuild only: the log) */
int sndChannelHeard(SNDCHAN *ch);                   /* +0x134 set (rebuild only: the log) */
const float *sndChannelPos(SNDCHAN *ch);            /* +0x100 (rebuild only: the log) */
const char *sndChannelSoundName(SNDCHAN *ch, int index);    /* rebuild only (the log) */
void sndUpdate(int n, const float *const *cams);    /* 0x4942b0 the frame, with the cameras' matrices */
void sndPause(int on);                              /* 0x4944d0 */
void sndSet3D(int on);                              /* 0x495980: DirectSound 3D for the channels made next */
int sndGet3D(void);                                 /* 0x495990 */
void sndStopAll(void);                              /* 0x4944a0 */
void sndTablesApply(void);                          /* 0x483fa0 snd.ini / chn.ini */
int sndReloadChanged(void);         /* rebuild only: the mods' live reload (the files whose source changed) */
/* sound.c: the objects' channels */
struct R3DINST;
struct R3DPROTO;
int soundObjHook(void *obj, int what);              /* 0x483b00 the scene's hook 0x710f24 */
int soundLoadProtoChannels(struct R3DPROTO *proto, MODOBJ *model);     /* 0x483830 */
void soundObjMove(struct R3DINST *inst);            /* 0x483860 the instance's channels at its place */
/* rebuild only, modern Lua (rc.playSound): a RIFF WAVE PCM / a game sound by name played once in 2D; 1 plays */
int sndPlayWave(const unsigned char *data, unsigned size, float dB);
unsigned sndPlayWaveH(const unsigned char *data, unsigned size, float dB, int loop);  /* (Lua 1.4) a handle */
unsigned sndPlayWaveH3(const unsigned char *data, unsigned size, float dB, int loop, int in3d);  /* (1.4) placed */
void sndWaveStop(unsigned h);
void sndWaveVolume(unsigned h, float dB);           /* (modern Weather) a 2D one's volume again */
int sndWavePlaying(unsigned h);
void sndWavePlace(unsigned h, const float *pos, float minDist, float maxDist);   /* (Lua 1.4) placed in the world */
void sndWavePan(unsigned h, float pan);
float sndWavePanTo(unsigned h, const float *pos);  /* (Lua 1.4) panned towards a point; the cosine */             /* (Lua 1.4) -1 .. 1 */
void sndAmbientMute(int on);                        /* (Lua 1.4 rc.levelAmbient) the level's ambience channels */
void sndChannelSetAmbient(SNDCHAN *ch, int on);     /* sound.c / water.c: a level's ambience channel */
int sndPlayGameSound(const char *name, float dB);
unsigned char *sndGameSoundFile(const char *name, unsigned *size);  /* modern PadSpeaker: the file's bytes (memFree) */
float sndEffectsGain(void);                         /* modern PadSpeaker: the effects' master as a gain, 0: off */
void sndOneShotsStop(void);
/* rebuild only, the [Sound] keys (src\sound\sndfx.c, include\sndfx.h): generated voices under the channels' rules,
 * a channel's file, the role of a script's or the weather's sound */
typedef struct SNDLIVE SNDLIVE;
struct SFXSRC;
SNDLIVE *sndLiveCreate(void (*gen)(void *ctx, float *mono, int frames), void *ctx, SNDCHAN *like, int in3d);
struct SFXSRC *sndLiveSrc(SNDLIVE *l);
void sndLiveRange(SNDLIVE *l, float minDist, float maxDist);
void sndLiveSet(SNDLIVE *l, int play, float dB, const float *pos);
void sndLiveFree(SNDLIVE *l);
void sndLiveFrame(void);
void sndOneShotFrame(void);
const char *sndAmbientFile(const char *chan);
int sndAmbientHeard(const char *file);
void sndWaveRole(unsigned h, int role, float strength);
unsigned char *sndChannelFile(SNDCHAN *ch, int index, unsigned *size, unsigned *sig, float *dB, const char **name);
int sndDiag(void);                                /* rebuild only: RCCARSRE_SNDDIAG is set (diagnostic log lines) */

#endif
