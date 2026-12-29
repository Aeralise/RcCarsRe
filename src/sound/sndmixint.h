/* sndmixint.h - the software mixer's own structures, shared by sndmix.c (the DirectSound-like mix) and sndmixx.c (the
 * extended one, include\sndmix.h). New code, not in the original. */
#ifndef SNDMIXINT_H
#define SNDMIXINT_H

#include "sndmix.h"

typedef struct SMPCM {
    int refs;
    unsigned char *data;
    unsigned bytes, frames;
    int channels, bits, rate, align;
} SMPCM;

typedef struct SM3D {
    int mode;
    float minDist, maxDist, pos[3], vel[3];
} SM3D;

struct SMBUF {
    SMPCM *pcm;
    SMBUF *next;
    int playing, loop, vol, pan, freq, is3d, pending;
    double pos;                     /* in frames */
    SM3D cur, pend;
    float gl, gr;                   /* the gains of the last block (ramps) */
    int started;                    /* the first block: no ramp from 0 */
    int fx;                         /* smSetReverb: the buffer sends to the reverb */
    float send, sendPrev;           /* the send's gain (its lRoom) now and at the last block's end */
    struct SMXSTATE *x;             /* the extended mix's part (sndmixx.c), NULL until it needs one */
    SMGEN gen;                      /* smCreateGen: a generated voice (no PCM) */
    void *genCtx;
    int tail, dead;                 /* (extended mix) stopped: one more block fades it out; released meanwhile */
};

typedef struct SMLIS {
    float pos[3], front[3], top[3], vel[3];
} SMLIS;


extern SMBUF *g_smVoices;
extern int g_smRate, g_smMaster;
extern SMLIS g_smLis;
extern float g_smSend[];            /* the I3DL2 reverb's send of the block (RV_BLOCK) */
#define RV_BLOCK 1024

void smLock(void);
void smUnlock(void);
void smLink(SMBUF *b);
void smVoiceGains(const SMBUF *b, float *gl, float *gr, double *pitch);
void smReverbRun(float *out, int frames);
void smxMix(float *out, int frames);
void smxFree(SMBUF *b);

#endif
