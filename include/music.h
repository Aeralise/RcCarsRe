/* Music and the game's sound address (src\sound\music.c: SNDMP, 'GSMP'; src\sound\sound.c: 'GSND'). */
#ifndef MUSIC_H
#define MUSIC_H

int musicCreateAddress(void);                       /* 'GSMP' at _GM_INIT_SYS_ADDR_SNDMP */
int musicPlay(int kind, int run, int style);        /* 0x486230 kind 1 the map's track, 2 the menus' music */
int musicResume(void);                              /* 0x486020 */
int musicStop(void);                                /* 0x486080 */
int musicSetVolume(float vol);                      /* 0x4863c0 */
int musicSettings(void);                            /* 0x486480 Use_BkSound, SoundBkVolume */
void musicReloadBegin(void);        /* rebuild only: the mods' live reload (the track's file closed) */
int musicReloadTracks(void);        /* rebuild only: the tracks' files looked up again, the menus' music again */

int soundCreateAddress(void);                       /* 'GSND' (game event 0xb) */
int soundStyle(void);                               /* Sound/Snd_Style, -1 when unset */
void soundGroundNoise(int on);                      /* 0x483230 the map's ground noise channel on / off */

void musicMixDuck(float dB);        /* rebuild only ([Sound] SoundMix) */
void musicDuck(float dB);           /* rebuild only (modern Lua 1.4): the race music lowered */

#endif
