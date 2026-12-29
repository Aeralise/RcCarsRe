/* The modern treatment of the sounds ([Sound] keys; new code, not in the original; src\sound\sndfx.c, sndamb.c;
 * research\reimpl\sound_modern.md): spaces, occlusion and distance, Doppler, variety, the mix's buses, the ambience and
 * the weather's sounds. All of it works on the game's thread, once a frame, with a fixed number of rays a second; the
 * mixer (sndmixx.c) glides to what it says. */
#ifndef SNDFX_H
#define SNDFX_H

struct SMBUF;
struct SNDCHAN;

enum { SFXR_WORLD, SFXR_ENGINE, SFXR_HIT, SFXR_IMPACT, SFXR_MSG, SFXR_AMB, SFXR_SCRIPT, SFXR_RAIN, SFXR_THUNDER };

typedef struct SFXSRC {             /* a source as this layer follows it */
    int role;                       /* SFXR_* */
    float strength;                 /* 0 .. 1 how hard (hits) */
    int fresh;                      /* its next frame is its first */
    int solo;                       /* a test aid (sndamb.c RCCARSRE_PUDSTEM): on the messages' bus, its own stem */
    /* found by the layer */
    int seen;                       /* it has a last place */
    float last[3], vel[3];          /* the last place, the smoothed velocity */
    float occ, occT;                /* occluded now, the last test's answer */
    float roof, roofT;              /* 0 open .. 1 enclosed, the same */
    float tested;                   /* s since the last test */
    float pitch;                    /* Doppler, now */
    float vPitch, vGain, vCut;      /* SoundVariety's draw for this start */
    float lastPitch;                /* the whole pitch set last (the clock's rate) */
    int lastFile;                   /* the sound of the last draw */
} SFXSRC;

int sfxWanted(void);                /* one of the [Sound] keys is on */
int sfxOn(void);                    /* .. and the own mixer runs */
int sfxSpaces(void);
void sfxStart(int on);              /* the driver has started (on: the extended mix) */
void sfxEnd(void);
void sfxSrcInit(SFXSRC *s);
void sfxBegin(struct SNDCHAN *ch);  /* a sound of the channel begins */
unsigned sfxClock(struct SNDCHAN *ch, unsigned ms);         /* its clock follows its pitch */
void sfxChannel(struct SNDCHAN *ch, struct SMBUF *voice, int now);
void sfxSource(SFXSRC *s, struct SMBUF *voice, const float *pos, int now);  /* pos NULL: a 2D sound */
void sfxFrame(float dt, int n, const float *const *cams, int paused);
void sfxLate(float dt);
void sfxTunnel(int in);             /* carsnd.c: a player's car is in a car_tunnel volume */
void sfxCar(int player, const float *pos);                  /* carsnd.c: a player's car's place */
void sndChannelStrength(struct SNDCHAN *ch, float v);
/* for sndamb.c */
const float *sfxListener(int *n, const float **vel);        /* the main listener's place, NULL none */
float sfxOpen(void);                /* 0 enclosed .. 1 open sky over the listener */
int sfxUnder(void);                 /* the camera is under water */

/* sndamb.c */
void ambFrame(float dt, int paused);
void ambMapEnd(void);
float ambMuffle(void);              /* the snow's: a cutoff for everything */

#endif
