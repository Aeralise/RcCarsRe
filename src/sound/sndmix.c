/* The software sound mixer for the SDL3 / Linux build (new code, not in the original; 2026-11-17; include\sndmix.h).
 * DirectSound 8's behaviour for the subset src\sound\snd.c uses:
 *   - volume: 1/100 dB, DSBVOLUME_MIN (-10000) silence; the primary buffer's volume (the master) on top;
 *   - pan (2D buffers): 1/100 dB of attenuation of the opposite channel (DirectSound's definition);
 *   - 3D buffers (mono), mode NORMAL: the distance d to the listener; gain = min / (min + rolloff * (d - min)) with d
 *     clamped to [min, max] (DirectSound's documented rolloff: 6 dB per doubling at rolloff 1; the same formula as
 *     OpenAL's DS3D-compatible "inverse distance clamped" model); beyond max silent (DSBCAPS_MUTE3DATMAXDISTANCE,
 *     which snd.c's 3D buffers have); the defaults min 1, max 1e9, rolloff 1, distance factor 1, Doppler 1, the
 *     listener at the origin, front +z, top +y (left-handed: right = top x front, as snd.c's SND3D log checks);
 *   - the stereo place of a 3D source: x = the cosine between the listener's right and the direction to the source,
 *     left gain min(1, sqrt(1 - x)), right gain min(1, sqrt(1 + x)) (equal power, 0 dB in front). This is an
 *     approximation: DirectSound's software 3D pan on stereo is not documented;
 *   - Doppler: f' = f * (c + Doppler * listener speed towards the source) / (c - Doppler * source speed towards the
 *     listener), c = 343.3 m/s / distance factor (DirectSound's speed of sound), the ratio clamped to 1/4 .. 4;
 *   - deferred 3D settings wait for smCommit (CommitDeferredSettings); immediate ones apply at once;
 *   - a duplicate shares the PCM and has its own position, volume, pan and 3D settings;
 *   - the I3DL2 reverb of DSBCAPS_CTRLFX buffers (smSetReverb, added 2026-11-17 for [Restored] TunnelReverb): an
 *     approximation, see "the I3DL2 reverb" below.
 * Resampling is linear; gains move linearly over one mixing block (no clicks when a car's sound jumps). */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "sndmixint.h"

SMBUF *g_smVoices;
int g_smRate = 48000, g_smMaster;
SMLIS g_smLis = {{0, 0, 0}, {0, 0, 1}, {0, 1, 0}, {0, 0, 0}};
static SMLIS s_lisPend;
static int s_lisPending;
static float s_rolloff = 1.0f, s_distance = 1.0f, s_doppler = 1.0f;
static void (*s_lock)(void), (*s_unlock)(void);

#define LOCK() (s_lock ? s_lock() : (void)0)
#define UNLOCK() (s_unlock ? s_unlock() : (void)0)

int smInit(int rate)
{
    g_smRate = rate > 0 ? rate : 48000;
    return 1;
}

void smTerm(void)
{
    while (g_smVoices) {
        g_smVoices->tail = 0;
        smRelease(g_smVoices);
    }
    s_lock = s_unlock = NULL;
}

void smLock(void)
{
    LOCK();
}

void smUnlock(void)
{
    UNLOCK();
}

void smSetLock(void (*lock)(void), void (*unlock)(void))
{
    s_lock = lock;
    s_unlock = unlock;
}

void smLink(SMBUF *b)
{
    LOCK();
    b->next = g_smVoices;
    g_smVoices = b;
    UNLOCK();
}

SMBUF *smCreate(const void *pcm, unsigned bytes, int channels, int bits, int rate, int is3d)
{
    SMPCM *p;
    SMBUF *b;
    if ((channels != 1 && channels != 2) || (bits != 8 && bits != 16) || rate <= 0 || (is3d && channels != 1))
        return NULL;                /* (DirectSound 3D takes mono buffers only) */
    p = (SMPCM *)calloc(1, sizeof(*p));
    b = (SMBUF *)calloc(1, sizeof(*b));
    if (!p || !b || !(p->data = (unsigned char *)malloc(bytes ? bytes : 1))) {
        if (p)
            free(p->data);
        free(p);
        free(b);
        return NULL;
    }
    memcpy(p->data, pcm, bytes);
    p->refs = 1;
    p->channels = channels;
    p->bits = bits;
    p->rate = rate;
    p->align = channels * bits / 8;
    p->bytes = bytes - bytes % (unsigned)p->align;
    p->frames = p->bytes / (unsigned)p->align;
    b->pcm = p;
    b->is3d = is3d;
    b->cur.mode = SM_MODE_NORMAL;
    b->cur.minDist = 1.0f;
    b->cur.maxDist = 1e9f;
    b->pend = b->cur;
    smLink(b);
    return b;
}

SMBUF *smDuplicate(SMBUF *src)
{
    SMBUF *b;
    if (!src || !src->pcm || !(b = (SMBUF *)calloc(1, sizeof(*b))))
        return NULL;
    LOCK();
    *b = *src;
    b->pcm->refs++;
    UNLOCK();
    b->playing = 0;
    b->pos = 0.0;
    b->started = 0;
    b->pending = 0;
    b->pend = b->cur;
    b->fx = 0;                      /* (a duplicate has no effect of its own) */
    b->send = b->sendPrev = 0.0f;
    b->x = NULL;
    b->tail = b->dead = 0;
    smLink(b);
    return b;
}

void smRelease(SMBUF *b)
{
    SMBUF **pp;
    if (!b)
        return;
    LOCK();
    if (b->tail && smXOn() && !b->dead) {   /* (extended mix: it fades out first, sndmixx.c frees it) */
        b->dead = 1;
        UNLOCK();
        return;
    }
    for (pp = &g_smVoices; *pp; pp = &(*pp)->next)
        if (*pp == b) {
            *pp = b->next;
            break;
        }
    UNLOCK();
    smxFree(b);
    if (b->pcm && --b->pcm->refs == 0) {
        free(b->pcm->data);
        free(b->pcm);
    }
    free(b);
}

void smPlay(SMBUF *b, int loop)
{
    if (!b)
        return;
    LOCK();
    b->loop = loop;
    if (!b->playing)
        b->started = 0;
    b->playing = 1;
    b->tail = 0;
    UNLOCK();
}

void smStop(SMBUF *b)
{
    if (!b)
        return;
    LOCK();
    b->tail = smXOn() && b->playing && b->started && !b->gen;
    b->playing = 0;
    UNLOCK();
}

int smPlaying(const SMBUF *b)
{
    return b && b->playing;
}

void smSetPosition(SMBUF *b, unsigned byte)
{
    if (!b)
        return;
    LOCK();
    b->pos = b->pcm && b->pcm->frames ? (double)((byte / (unsigned)b->pcm->align) % b->pcm->frames) : 0.0;
    UNLOCK();
}

unsigned smGetPosition(const SMBUF *b)
{
    return b && b->pcm ? (unsigned)b->pos * (unsigned)b->pcm->align : 0;
}

void smSetVolume(SMBUF *b, int centiDb)
{
    if (b)
        b->vol = centiDb < SM_VOLUME_MIN ? SM_VOLUME_MIN : centiDb > 0 ? 0 : centiDb;
}

int smGetVolume(const SMBUF *b)
{
    return b ? b->vol : 0;
}

void smSetPan(SMBUF *b, int centiDb)
{
    if (b)
        b->pan = centiDb < -10000 ? -10000 : centiDb > 10000 ? 10000 : centiDb;
}

int smGetPan(const SMBUF *b)
{
    return b ? b->pan : 0;
}

void smSetFrequency(SMBUF *b, int hz)
{
    if (b)
        b->freq = hz;
}

static SM3D *set3d(SMBUF *b, int deferred)
{
    if (!deferred)
        return &b->cur;
    if (!b->pending) {
        b->pend = b->cur;
        b->pending = 1;
    }
    return &b->pend;
}

void sm3DMode(SMBUF *b, int mode, int deferred)
{
    if (!b)
        return;
    LOCK();
    set3d(b, deferred)->mode = mode;
    UNLOCK();
}

void sm3DDistances(SMBUF *b, float minDist, float maxDist, int deferred)
{
    SM3D *s;
    if (!b)
        return;
    LOCK();
    s = set3d(b, deferred);
    s->minDist = minDist;
    s->maxDist = maxDist;
    UNLOCK();
}

void sm3DPosition(SMBUF *b, const float pos[3], int deferred)
{
    if (!b)
        return;
    LOCK();
    memcpy(set3d(b, deferred)->pos, pos, sizeof(float) * 3);
    UNLOCK();
}

void sm3DVelocity(SMBUF *b, const float vel[3], int deferred)
{
    if (!b)
        return;
    LOCK();
    memcpy(set3d(b, deferred)->vel, vel, sizeof(float) * 3);
    UNLOCK();
}

void smListener(const float pos[3], const float front[3], const float top[3], const float vel[3], int deferred)
{
    SMLIS l;
    memcpy(l.pos, pos, sizeof(l.pos));
    memcpy(l.front, front, sizeof(l.front));
    memcpy(l.top, top, sizeof(l.top));
    if (vel)
        memcpy(l.vel, vel, sizeof(l.vel));
    else
        memset(l.vel, 0, sizeof(l.vel));
    LOCK();
    if (deferred) {
        s_lisPend = l;
        s_lisPending = 1;
    } else
        g_smLis = l;
    UNLOCK();
}

void smListenerFactors(float rolloff, float distance, float doppler)
{
    LOCK();
    s_rolloff = rolloff;
    s_distance = distance > 0.0f ? distance : 1.0f;
    s_doppler = doppler;
    UNLOCK();
}

void smCommit(void)
{
    SMBUF *b;
    LOCK();
    if (s_lisPending)
        g_smLis = s_lisPend;
    s_lisPending = 0;
    for (b = g_smVoices; b; b = b->next)
        if (b->pending) {
            b->cur = b->pend;
            b->pending = 0;
        }
    UNLOCK();
}

void smSetMaster(int centiDb)
{
    g_smMaster = centiDb < SM_VOLUME_MIN ? SM_VOLUME_MIN : centiDb > 0 ? 0 : centiDb;
}

float smDbGain(int centiDb)
{
    if (centiDb <= SM_VOLUME_MIN)
        return 0.0f;
    return (float)pow(10.0, (double)centiDb / 2000.0);
}

float smDistanceGain(float dist, float minDist, float maxDist, float rolloff, int muteAtMax)
{
    float d = dist;
    if (muteAtMax && dist > maxDist)
        return 0.0f;
    if (minDist <= 0.0f)
        minDist = 1e-6f;
    if (d < minDist)
        d = minDist;
    if (d > maxDist)
        d = maxDist;
    return minDist / (minDist + rolloff * (d - minDist));
}

static float dot3(const float *a, const float *b)
{
    return a[0] * b[0] + a[1] * b[1] + a[2] * b[2];
}

/* the voice's gains for this block and its pitch ratio (Doppler) */
void smVoiceGains(const SMBUF *b, float *gl, float *gr, double *pitch)
{
    float g = smDbGain(b->vol) * smDbGain(g_smMaster);
    *pitch = 1.0;
    if (b->is3d && b->cur.mode != SM_MODE_DISABLE) {
        float rel[3], right[3], d, x, l, r;
        const float *t = g_smLis.top, *f = g_smLis.front;
        if (b->cur.mode == SM_MODE_HEADRELATIVE) {
            rel[0] = b->cur.pos[0], rel[1] = b->cur.pos[1], rel[2] = b->cur.pos[2];
            right[0] = 1.0f, right[1] = 0.0f, right[2] = 0.0f;
        } else {
            rel[0] = b->cur.pos[0] - g_smLis.pos[0];
            rel[1] = b->cur.pos[1] - g_smLis.pos[1];
            rel[2] = b->cur.pos[2] - g_smLis.pos[2];
            right[0] = t[1] * f[2] - t[2] * f[1];       /* top x front (left-handed) */
            right[1] = t[2] * f[0] - t[0] * f[2];
            right[2] = t[0] * f[1] - t[1] * f[0];
            x = (float)sqrt(dot3(right, right));
            if (x > 1e-6f)
                right[0] /= x, right[1] /= x, right[2] /= x;
        }
        d = (float)sqrt(dot3(rel, rel));
        g *= smDistanceGain(d, b->cur.minDist, b->cur.maxDist, s_rolloff, 1);
        x = d > 1e-6f ? dot3(rel, right) / d : 0.0f;
        x = x < -1.0f ? -1.0f : x > 1.0f ? 1.0f : x;
        l = (float)sqrt(1.0 - x);
        r = (float)sqrt(1.0 + x);
        *gl = g * (l > 1.0f ? 1.0f : l);
        *gr = g * (r > 1.0f ? 1.0f : r);
        if (d > 1e-6f && s_doppler > 0.0f && b->cur.mode == SM_MODE_NORMAL) {
            float c = 343.3f / s_distance, u[3], vs, vl;
            u[0] = -rel[0] / d, u[1] = -rel[1] / d, u[2] = -rel[2] / d;     /* source -> listener */
            vs = dot3(b->cur.vel, u) * s_doppler;                         /* the source towards the listener */
            vl = -dot3(g_smLis.vel, u) * s_doppler;                         /* the listener towards the source */
            if (c - vs > 0.0f) {
                *pitch = (double)(c + vl) / (double)(c - vs);
                *pitch = *pitch < 0.25 ? 0.25 : *pitch > 4.0 ? 4.0 : *pitch;
            }
        }
        return;
    }
    *gl = *gr = g;
    if (b->pan > 0)
        *gl *= smDbGain(-b->pan);
    else if (b->pan < 0)
        *gr *= smDbGain(b->pan);
}

static float sampleAt(const SMPCM *p, unsigned frame, int ch)
{
    if (p->bits == 16) {
        const short *s = (const short *)p->data;
        return (float)s[frame * (unsigned)p->channels + (unsigned)ch] * (1.0f / 32768.0f);
    }
    return ((float)p->data[frame * (unsigned)p->channels + (unsigned)ch] - 128.0f) * (1.0f / 128.0f);
}

/* ---- the I3DL2 reverb (added 2026-11-17, [Restored] TunnelReverb; sndmix.h smSetReverb) ----
 * An approximation of DirectSound's I3DL2 reverb DMO from the documented meaning of the parameters (the DMO's own
 * algorithm is not documented):
 *   - the send (every FX buffer's mix, (left + right) / 2, times the gain of its lRoom) through a one-pole low-pass
 *     whose gain at flHFReference is lRoomHF (DC gain 1);
 *   - early reflections: four taps per side after flReflectionsDelay (spread over 18 ms), at lReflections;
 *   - the late reverb after flReflectionsDelay + flReverbDelay: 8 parallel feedback combs per side (Freeverb's
 *     lengths, the right side 23 samples longer, scaled by the rate and flDensity), each with the feedback that
 *     makes it fall 60 dB in flDecayTime and an in-loop low-pass that makes it fall 60 dB in flDecayTime *
 *     flDecayHFRatio at flHFReference; then 4 series all-passes whose gain follows flDiffusion; normalised to the
 *     send's power and scaled by lReverb;
 *   - flRoomRolloffFactor (0 in every preset) is not modelled.
 * One reverb is shared by all FX buffers (the game uses one preset; a linear reverb of the sum is the sum of the
 * reverbs), so its tail also rings on after a buffer stops (DirectSound's per-buffer effect ends with the buffer). */
#define RV_PRE 32768                /* the input delay line: up to 0.68 s at 48 kHz (presets: <= 0.4 s) */
#define RV_COMBS 8
#define RV_APS 4
#define RV_COMBMAX 2048
#define RV_APMAX 1024

static const int s_rvComb[RV_COMBS] = {1116, 1188, 1277, 1356, 1422, 1491, 1557, 1617};   /* at 44.1 kHz */
static const int s_rvAp[RV_APS] = {556, 441, 341, 225};
static const float s_rvTapL[4] = {0.0f, 0.0040f, 0.0093f, 0.0150f}, s_rvTapR[4] = {0.0021f, 0.0063f, 0.0114f, 0.0177f};

static struct {
    int set;                        /* parameters given at least once */
    SMREVERB p;                     /* (p.room unused: each buffer's send carries it) */
    float pre[RV_PRE];
    int preIdx;
    float comb[2][RV_COMBS][RV_COMBMAX], combStore[2][RV_COMBS], combFb[2][RV_COMBS], combDamp[2][RV_COMBS];
    int combLen[2][RV_COMBS], combIdx[2][RV_COMBS];
    float ap[2][RV_APS][RV_APMAX], apG;
    int apLen[2][RV_APS], apIdx[2][RV_APS];
    float hfA, hfZ;                 /* the lRoomHF low-pass */
    float dcR, dcX, dcY;            /* a 40 Hz DC blocker on the send (every comb resonates at 0 Hz) */
    int tapL[4], tapR[4], late;     /* in samples */
    float erGain, lateGain;
    long idle;                      /* samples since the last non-zero send (the tail is skipped once it is over) */
} s_rv;
float g_smSend[RV_BLOCK];

/* a one-pole low-pass y = (1 - a) x + a y' with gain g (0 .. 1) at the frequency whose cosine (of 2 pi f / rate) is
 * cw: the root < 1 of (g^2 - 1) a^2 + (2 - 2 g^2 cw) a + (g^2 - 1) = 0 */
static float lpCoeff(float g, float cw)
{
    float g2, b;
    if (g >= 0.9999f)
        return 0.0f;
    if (g < 0.001f)
        g = 0.001f;
    g2 = g * g;
    b = (2.0f - 2.0f * g2 * cw) / (1.0f - g2);
    return (b - (float)sqrt(b * b - 4.0f)) * 0.5f;
}

static void reverbSetup(const SMREVERB *p)
{
    float cw = (float)cos(2.0 * 3.14159265358979 * (p->hfReference > 20.0f ? p->hfReference : 5000.0f) / g_smRate);
    float scale = (float)g_smRate / 44100.0f * (0.6f + 0.4f * (p->density < 0.0f ? 0.0f : p->density > 100.0f ? 100.0f :
                                                             p->density) * 0.01f);
    float decay = p->decayTime > 0.1f ? p->decayTime : 0.1f, hf = decay * (p->decayHFRatio > 0.1f ? p->decayHFRatio : 0.1f);
    float gsum = 0.0f;
    int s, i;
    s_rv.p = *p;
    s_rv.hfA = lpCoeff(smDbGain(p->roomHF), cw);
    s_rv.dcR = 1.0f - 2.0f * 3.14159265f * 40.0f / (float)g_smRate;
    for (s = 0; s < 2; s++)
        for (i = 0; i < RV_COMBS; i++) {
            int len = (int)((float)s_rvComb[i] * scale) + (s ? 23 : 0);
            float g, ghf;
            len = len < 16 ? 16 : len > RV_COMBMAX ? RV_COMBMAX : len;
            g = (float)pow(10.0, -3.0 * len / (decay * g_smRate));
            ghf = (float)pow(10.0, -3.0 * len / (hf * g_smRate));
            s_rv.combLen[s][i] = len;
            if (s_rv.combIdx[s][i] >= len)
                s_rv.combIdx[s][i] = 0;
            s_rv.combFb[s][i] = g;
            s_rv.combDamp[s][i] = ghf < g ? lpCoeff(ghf / g, cw) : 0.0f;
            gsum += g * g;
        }
    for (s = 0; s < 2; s++)
        for (i = 0; i < RV_APS; i++) {
            int len = (int)((float)s_rvAp[i] * (float)g_smRate / 44100.0f) + (s ? 23 : 0);
            s_rv.apLen[s][i] = len > RV_APMAX ? RV_APMAX : len;
            if (s_rv.apIdx[s][i] >= s_rv.apLen[s][i])
                s_rv.apIdx[s][i] = 0;
        }
    s_rv.apG = 0.7f * (p->diffusion < 0.0f ? 0.0f : p->diffusion > 100.0f ? 100.0f : p->diffusion) * 0.01f;
    for (i = 0; i < 4; i++) {
        s_rv.tapL[i] = (int)((p->reflectionsDelay + s_rvTapL[i]) * g_smRate);
        s_rv.tapR[i] = (int)((p->reflectionsDelay + s_rvTapR[i]) * g_smRate);
        if (s_rv.tapL[i] >= RV_PRE)
            s_rv.tapL[i] = RV_PRE - 1;
        if (s_rv.tapR[i] >= RV_PRE)
            s_rv.tapR[i] = RV_PRE - 1;
    }
    s_rv.late = (int)((p->reflectionsDelay + p->reverbDelay) * g_smRate);
    if (s_rv.late >= RV_PRE)
        s_rv.late = RV_PRE - 1;
    s_rv.erGain = smDbGain(p->reflections) * 0.5f;     /* (4 uncorrelated taps: 1 / sqrt(4)) */
    gsum /= 2 * RV_COMBS;                               /* the combs' mean g^2: power 1 / (1 - g^2) each */
    s_rv.lateGain = smDbGain(p->reverb) * (float)sqrt((1.0f - gsum) / RV_COMBS);
    s_rv.set = 1;
}

void smSetReverb(SMBUF *b, const SMREVERB *p)
{
    if (!b)
        return;
    LOCK();
    if (!p)
        b->fx = 0;
    else {
        SMREVERB q = *p;
        b->fx = 1;
        b->send = smDbGain(p->room);
        q.room = 0;
        if (!s_rv.set || memcmp(&q, &s_rv.p, sizeof(q)))
            reverbSetup(&q);
    }
    if (!b->fx)
        b->send = 0.0f;
    UNLOCK();
}

/* the reverb of g_smSend's frames added into out */
void smReverbRun(float *out, int frames)
{
    int i, s, k;
    long tail;
    if (!s_rv.set)
        return;
    tail = (long)((s_rv.p.decayTime * 1.5f + 0.5f) * g_smRate) + s_rv.late;
    for (i = 0; i < frames; i++)
        if (g_smSend[i] != 0.0f)
            break;
    if (i == frames) {
        if (s_rv.idle > tail)
            return;                 /* (silent: the tail is over) */
        s_rv.idle += frames;
    } else
        s_rv.idle = 0;
    for (i = 0; i < frames; i++) {
        float x, e[2] = {0.0f, 0.0f}, lin;
        s_rv.dcY = g_smSend[i] - s_rv.dcX + s_rv.dcR * s_rv.dcY;
        s_rv.dcX = g_smSend[i];
        s_rv.hfZ = (1.0f - s_rv.hfA) * s_rv.dcY + s_rv.hfA * s_rv.hfZ;
        x = s_rv.hfZ;
        s_rv.pre[s_rv.preIdx] = x;
        for (k = 0; k < 4; k++) {
            e[0] += s_rv.pre[(s_rv.preIdx - s_rv.tapL[k] + RV_PRE) % RV_PRE];
            e[1] += s_rv.pre[(s_rv.preIdx - s_rv.tapR[k] + RV_PRE) % RV_PRE];
        }
        lin = s_rv.pre[(s_rv.preIdx - s_rv.late + RV_PRE) % RV_PRE];
        s_rv.preIdx = (s_rv.preIdx + 1) % RV_PRE;
        for (s = 0; s < 2; s++) {
            float sum = 0.0f, y;
            for (k = 0; k < RV_COMBS; k++) {
                float *c = &s_rv.comb[s][k][s_rv.combIdx[s][k]], o = *c, d = s_rv.combDamp[s][k];
                s_rv.combStore[s][k] = o * (1.0f - d) + s_rv.combStore[s][k] * d;
                if (fabsf(s_rv.combStore[s][k]) < 1e-20f)
                    s_rv.combStore[s][k] = 0.0f;
                *c = lin + s_rv.combStore[s][k] * s_rv.combFb[s][k];
                if (++s_rv.combIdx[s][k] >= s_rv.combLen[s][k])
                    s_rv.combIdx[s][k] = 0;
                sum += o;
            }
            y = sum;
            for (k = 0; k < RV_APS; k++) {
                float *a = &s_rv.ap[s][k][s_rv.apIdx[s][k]], o = *a, v = -s_rv.apG * y + o;
                *a = y + s_rv.apG * v;
                if (fabsf(*a) < 1e-20f)
                    *a = 0.0f;
                if (++s_rv.apIdx[s][k] >= s_rv.apLen[s][k])
                    s_rv.apIdx[s][k] = 0;
                y = v;
            }
            out[2 * i + s] += e[s] * s_rv.erGain + y * s_rv.lateGain;
        }
    }
}

/* the reverb alone (the Win32 build's fallback when DirectSound's I3DL2 DMO is missing, src\sound\snd.c): the mono
 * send's frames through the shared reverb with the parameters p (p->room scales the send), its stereo output into
 * out (cleared first); at the rate of smInit */
void smReverbProcess(const SMREVERB *p, const float *send, float *out, int frames)
{
    SMREVERB q = *p;
    float g = smDbGain(p->room);
    q.room = 0;
    if (!s_rv.set || memcmp(&q, &s_rv.p, sizeof(q)))
        reverbSetup(&q);
    memset(out, 0, sizeof(float) * 2 * (size_t)frames);
    while (frames > 0) {
        int n = frames > RV_BLOCK ? RV_BLOCK : frames, i;
        for (i = 0; i < n; i++)
            g_smSend[i] = send[i] * g;
        smReverbRun(out, n);
        send += n;
        out += 2 * n;
        frames -= n;
    }
}

static void mixBlock(float *out, int frames);

void smMix(float *out, int frames)
{
    if (smXOn()) {                  /* (the [Sound] keys: sndmixx.c) */
        smxMix(out, frames);
        return;
    }
    memset(out, 0, sizeof(float) * 2 * (size_t)frames);
    while (frames > 0) {
        int n = frames > RV_BLOCK ? RV_BLOCK : frames;
        mixBlock(out, n);
        out += 2 * n;
        frames -= n;
    }
}

static void mixBlock(float *out, int frames)
{
    SMBUF *b;
    int sends = 0;
    for (b = g_smVoices; b; b = b->next) {
        const SMPCM *p = b->pcm;
        float gl, gr, l0, r0, s0, s1;
        double pitch, step;
        int i;
        if (!b->playing || !p || !p->frames) {
            b->sendPrev = 0.0f;
            continue;
        }
        smVoiceGains(b, &gl, &gr, &pitch);
        s0 = b->sendPrev;               /* (the reverb's send, ramped over the block as the gains are) */
        s1 = b->fx ? b->send : 0.0f;
        if ((s0 > 0.0f || s1 > 0.0f) && !sends++)
            memset(g_smSend, 0, sizeof(float) * (size_t)frames);
        if (!b->started) {
            b->gl = gl;
            b->gr = gr;
            b->started = 1;
        }
        l0 = b->gl;
        r0 = b->gr;
        step = (double)(b->freq > 0 ? b->freq : p->rate) * pitch / (double)g_smRate;
        for (i = 0; i < frames; i++) {
            unsigned f0 = (unsigned)b->pos, f1 = f0 + 1;
            float t = (float)(b->pos - (double)f0), a = (float)(i + 1) / (float)frames, sl, sr;
            float kl = l0 + (gl - l0) * a, kr = r0 + (gr - r0) * a;
            if (f1 >= p->frames)
                f1 = b->loop ? 0 : f0;
            sl = sampleAt(p, f0, 0) * (1.0f - t) + sampleAt(p, f1, 0) * t;
            sr = p->channels == 2 ? sampleAt(p, f0, 1) * (1.0f - t) + sampleAt(p, f1, 1) * t : sl;
            out[2 * i] += sl * kl;
            out[2 * i + 1] += sr * kr;
            if (s0 > 0.0f || s1 > 0.0f)
                g_smSend[i] += (sl * kl + sr * kr) * 0.5f * (s0 + (s1 - s0) * a);
            b->pos += step;
            if (b->pos >= (double)p->frames) {
                if (b->loop)
                    b->pos = fmod(b->pos, (double)p->frames);
                else {
                    b->pos = 0.0;   /* (DirectSound: the play cursor at the start after a one-shot ends) */
                    b->playing = 0;
                    break;
                }
            }
        }
        b->gl = gl;
        b->gr = gr;
        b->sendPrev = b->playing ? s1 : 0.0f;
    }
    if (!sends)
        memset(g_smSend, 0, sizeof(float) * (size_t)frames);
    smReverbRun(out, frames);
}
