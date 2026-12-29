/* The live engine ([Sound] EngineSound; new code, not in the original; 2026-12-29; include\engsnd.h).
 *
 * The original enters a 28 s recording of a full acceleration at the speed band's point and lets it run (0x50a410):
 * the sound does not follow the car. The recordings themselves are of a car with gears: `motor_accel1` climbs from 120
 * to 163 Hz (its firing frequency) in the first band, falls back and climbs again in the next ones, exactly at the
 * entries 0 / 1380 / 3350 / 6810 ms of the table 0x573ad8. So nothing has to be invented:
 *
 *  - the analysis (engSetMake, in a thread of its own): the firing frequency of every 23 ms of each clip (a harmonic
 *    sum over the spectrum above its own background, the best path by dynamic programming so that octaves don't
 *    flip), its loudness, and the gears' lowest and highest revs at the entries of the original's own table;
 *  - the car's revs: the recording's gears laid over the original's speed bands (0, 10, 26, 35 km/h), with inertia,
 *    a clutch from a standstill, a short lift at a gear change, and free revving in the air or with spinning wheels;
 *  - a layer (idle, under load, off the throttle, reverse, spinning wheels, booster, in the air) is a player that
 *    reads its recordings where they have the wanted revs, on and on as they were recorded, only bent by the few per
 *    cent that remain. When the recording has moved away from the wanted revs, or ends, it goes on at another place
 *    that has them: the new place is shifted within one period to where it fits the old one best (WSOLA) and the two
 *    are cross-faded. No loop repeats, no oscillator is involved: every sample is the car's own recording;
 *  - the load (the throttle) balances the layers and opens a low-pass; slow small wandering of revs and level. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "engsnd.h"
#include "carsnd.h"
#include "plat.h"

#ifdef _WIN32
void __cdecl logMsg(const char *fmt, ...);
#else
void logMsg(const char *fmt, ...);
#endif

#define PI 3.14159265358979f
#define OUT_RATE 48000.0f

/* ---- tuning ---- */
#define F_MIN 62.0f                 /* Hz, the firing frequencies looked for */
#define F_MAX 200.0f
#define F_STEP 1.004f
#define F_CANDS 294
#define AN_RATE 11025               /* the analysis' rate */
#define AN_WIN 2048                 /* 186 ms */
#define AN_FFT 8192
#define AN_HOP 512                  /* 46 ms; the frames of 23 ms are made in between */
#define AN_HARM 14
#define CONF_MIN 0.55f              /* below: the clip has no pitch to follow */
#define BEND_MAX 0.07f              /* the recording bent more than this looks for a better place */
#define JUMP_MIN 0.045f             /* s between two such moves */
#define FADE_S 0.030f               /* their cross-fade */
#define SHIFT_LIFT 0.085f           /* s off the throttle at a gear change */
#define TOP_KMH 48.0f               /* where the last gear reaches the engine loop's revs */
#define SPIN_REVS 1.22f             /* free revving: this much over the highest recorded revs */
#define DOWN_KMH 2.5f               /* the hysteresis of the gears */

#define MAXCLIP 4
#define SETS 10

typedef struct BODY {               /* a layer's recordings, one after the other */
    short *s;
    int n;
    float rate;
    float *lo;                      /* decimated by 4, for the fitting */
    int nFr;                        /* frames of HOPS samples */
    float *f0, *rms;                /* per frame */
    unsigned char *end;             /* per frame: too near a clip's end to begin here */
    int clip0[MAXCLIP + 1], nClip;  /* the clips' first samples */
    float ref;                      /* the usual loudness */
    float fMin, fMax;               /* the revs in it */
    int pitched;
    float gain;                     /* the game's volume */
    short *bin;                     /* frames sorted by their frequency */
    int nBin;
} BODY;
#define HOPS 1024                   /* samples a frame (23 ms at 44.1 kHz) */

struct ENGSET {
    char key[512];
    int refs, state;                /* 0 working, 1 ready, -1 none */
    unsigned used;
    BODY b[EL_LAYERS];
    float gearLo[5], gearHi[5], idle, revLo, revHi;
    /* the thread's work */
    ENGSRC src[EL_LAYERS * MAXCLIP];
    int nSrc;
    void *thread;
};

typedef struct READER {             /* a layer being played */
    double pos, old;                /* samples in the body; the place faded away from */
    float fade;                     /* 1 .. 0 the old one's share left */
    float since;                    /* s since the last move */
    float gain, want;               /* now, asked for */
    float gA, gB;                   /* the loudness corrections of the two places */
    int live;
} READER;

struct ENGINE {
    ENGSET *set;
    /* asked for by the game's frame (single floats, written whole) */
    volatile float tFreq, tLoad, tGain[EL_LAYERS], tMaster, tBurble;
    /* the game's side */
    int gear;
    float freq, load, shift, airTime, revSeen, offTime;
    /* the mixer's side */
    float f1, f2, l1, master, wob, wobT, wobLeft, amp, ampT, burble, burbN;
    float z1, z2;
    READER r[EL_LAYERS];
    unsigned rnd, jumps;
    float srcF;
    int begun;
    double phase;
};

static float frnd(unsigned *r)      /* 0 .. 1 */
{
    *r = *r * 1664525u + 1013904223u;
    return (float)(*r >> 8) * (1.0f / 16777216.0f);
}

/* ---- the analysis ---- */

static unsigned rd32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

/* a RIFF WAVE PCM's samples as mono 16 bit */
static short *waveMono(const unsigned char *d, unsigned size, int *n, int *rate)
{
    const unsigned char *p, *fmt = NULL, *pcm = NULL;
    unsigned len, pl = 0;
    int ch, bits, i, k, fr;
    short *o;
    if (size < 12 || memcmp(d, "RIFF", 4) || memcmp(d + 8, "WAVE", 4))
        return NULL;
    for (p = d + 12; p + 8 <= d + size; p += 8 + ((len + 1) & ~1u)) {
        len = rd32(p + 4);
        if (p + 8 + len > d + size)
            len = (unsigned)(d + size - p - 8);
        if (!memcmp(p, "fmt ", 4) && len >= 16)
            fmt = p + 8;
        else if (!memcmp(p, "data", 4))
            pcm = p + 8, pl = len;
    }
    if (!fmt || !pcm || (fmt[0] | fmt[1] << 8) != 1)
        return NULL;
    ch = fmt[2] | fmt[3] << 8;
    bits = fmt[14] | fmt[15] << 8;
    *rate = (int)rd32(fmt + 4);
    if (ch < 1 || ch > 2 || (bits != 8 && bits != 16) || *rate < 8000 || *rate > 96000)
        return NULL;
    fr = (int)(pl / (unsigned)(ch * bits / 8));
    if (fr < 1 || !(o = (short *)malloc(sizeof(short) * (size_t)fr)))
        return NULL;
    for (i = 0; i < fr; i++) {
        int v = 0;
        for (k = 0; k < ch; k++)
            v += bits == 16 ? (short)(pcm[(i * ch + k) * 2] | pcm[(i * ch + k) * 2 + 1] << 8) : ((int)pcm[i * ch + k] - 128) * 256;
        o[i] = (short)(v / ch);
    }
    *n = fr;
    return o;
}

static void fft(float *re, float *im, int n, const float *cs, const float *sn)
{
    int i, j, len;
    for (i = 1, j = 0; i < n; i++) {
        int bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j) {
            float t = re[i];
            re[i] = re[j], re[j] = t;
            t = im[i], im[i] = im[j], im[j] = t;
        }
    }
    for (len = 2; len <= n; len <<= 1) {
        int h = len / 2, st = n / len, k;
        for (i = 0; i < n; i += len)
            for (k = 0; k < h; k++) {
                float c = cs[k * st], s = sn[k * st];
                float a = re[i + k + h] * c + im[i + k + h] * s, b = im[i + k + h] * c - re[i + k + h] * s;
                re[i + k + h] = re[i + k] - a, im[i + k + h] = im[i + k] - b;
                re[i + k] += a, im[i + k] += b;
            }
    }
}

/* one spectrum's harmonic sums: the log spectrum less its background (a 400 Hz mean), at most 3 (e-folds) */
static void harmonics(const float *re, const float *im, int second, float *score, float *l, float *d)
{
    int nb = 1300, i, k, w = (int)(400.0f * AN_FFT / AN_RATE) / 2;      /* (1300 bins of 1.35 Hz: 1.75 .. 3.5 kHz) */
    double run = 0.0;
    nb = 2300;
    for (i = 0; i < nb + w + 1; i++) {      /* two real signals in one complex transform */
        int j = (AN_FFT - i) & (AN_FFT - 1);
        float a, b;
        if (!second)
            a = 0.5f * (re[i] + re[j]), b = 0.5f * (im[i] - im[j]);
        else
            a = 0.5f * (im[i] + im[j]), b = 0.5f * (re[j] - re[i]);
        l[i] = 0.5f * logf(a * a + b * b + 1e-9f);
    }
    for (i = 0; i <= w; i++)
        run += l[i];
    for (i = 0; i < nb; i++) {
        int lo = i - w < 0 ? 0 : i - w, hi = i + w;
        float v = l[i] - (float)(run / (hi - lo + 1));
        d[i] = v < 0.0f ? 0.0f : v > 3.0f ? 3.0f : v;
        run += l[i + w + 1];
        if (i - w >= 0)
            run -= l[i - w];
    }
    {
        float f = F_MIN;
        for (k = 0; k < F_CANDS; k++, f *= F_STEP) {
            float s = 0.0f, wgt = 1.0f, sum = 0.0f;
            int h;
            for (h = 1; h <= AN_HARM; h++) {
                float b = f * (float)h * AN_FFT / AN_RATE, t;
                int j = (int)b;
                if (j + 1 >= nb)
                    break;
                t = b - (float)j;
                wgt *= 0.92f;
                s += wgt * (d[j] + (d[j + 1] - d[j]) * t);
                sum += wgt;
                b = f * ((float)h - 0.5f) * AN_FFT / AN_RATE;      /* half way: a sign of the octave below */
                j = (int)b;
                t = b - (float)j;
                s -= 0.35f * wgt * (d[j] + (d[j + 1] - d[j]) * t);
            }
            score[k] = sum > 0.0f ? s / sum : 0.0f;
        }
    }
}

/* the firing frequency along a clip: *conf the path's mean score; f: a value per HOPS samples of the clip */
static float median(const float *v, int n);

static int trackPitch(const short *s, int n, float rate, float *f, int nFr, float *conf)
{
    int dec = (int)(rate / AN_RATE + 0.5f), nd, nh, i, k, h, ok = 0;
    float *x = NULL, *re = NULL, *im = NULL, *cs = NULL, *sn = NULL, *sc = NULL, *l = NULL, *d = NULL, *win = NULL, *best = NULL;
    short *from = NULL;
    float fs;
    if (dec < 1)
        dec = 1;
    fs = rate / (float)dec;         /* (11025 for the game's files; another rate only scales the scores' axis) */
    nd = n / dec;
    nh = nd > AN_WIN ? (nd - AN_WIN) / AN_HOP + 1 : 1;
    x = (float *)calloc((size_t)nd + AN_WIN + 1, sizeof(float));
    re = (float *)malloc(sizeof(float) * AN_FFT);
    im = (float *)malloc(sizeof(float) * AN_FFT);
    cs = (float *)malloc(sizeof(float) * AN_FFT / 2);
    sn = (float *)malloc(sizeof(float) * AN_FFT / 2);
    win = (float *)malloc(sizeof(float) * AN_WIN);
    l = (float *)malloc(sizeof(float) * AN_FFT);
    d = (float *)malloc(sizeof(float) * AN_FFT);
    sc = (float *)malloc(sizeof(float) * F_CANDS * (size_t)(nh + 1));
    best = (float *)malloc(sizeof(float) * F_CANDS * 2);
    from = (short *)malloc(sizeof(short) * F_CANDS * (size_t)nh);
    if (!x || !re || !im || !cs || !sn || !win || !l || !d || !sc || !best || !from)
        goto out;
    for (i = 0; i < nd; i++) {      /* a triangle of 2 dec - 1 samples: enough of a low-pass for the analysis */
        float v = 0.0f;
        for (k = 1 - dec; k < dec; k++) {
            int j = i * dec + k;
            if (j >= 0 && j < n)
                v += (float)s[j] * (float)(dec - abs(k));
        }
        x[i] = v / ((float)dec * (float)dec * 32768.0f);
    }
    for (i = 0; i < AN_FFT / 2; i++)
        cs[i] = cosf(2.0f * PI * (float)i / AN_FFT), sn[i] = sinf(2.0f * PI * (float)i / AN_FFT);
    for (i = 0; i < AN_WIN; i++)
        win[i] = 0.5f - 0.5f * cosf(2.0f * PI * ((float)i + 0.5f) / AN_WIN);
    for (h = 0; h < nh; h += 2) {
        memset(re, 0, sizeof(float) * AN_FFT);
        memset(im, 0, sizeof(float) * AN_FFT);
        for (i = 0; i < AN_WIN; i++) {
            re[i] = x[h * AN_HOP + i] * win[i];
            if (h + 1 < nh)
                im[i] = x[(h + 1) * AN_HOP + i] * win[i];
        }
        fft(re, im, AN_FFT, cs, sn);
        harmonics(re, im, 0, sc + F_CANDS * h, l, d);
        if (h + 1 < nh)
            harmonics(re, im, 1, sc + F_CANDS * (h + 1), l, d);
    }
    /* the best path: a move costs by its size, one of up to 6 % next to nothing (a gear change is 25 %) */
    for (k = 0; k < F_CANDS; k++)
        best[k] = sc[k];
    for (h = 1; h < nh; h++) {
        float *a = best + F_CANDS * ((h - 1) & 1), *b = best + F_CANDS * (h & 1), top = -1e9f;
        int kt = 0;
        for (k = 0; k < F_CANDS; k++)
            if (a[k] > top)
                top = a[k], kt = k;
        for (k = 0; k < F_CANDS; k++) {
            float m = top - 1.0f - 0.004f * (float)abs(k - kt);
            int j, w = kt, lo = k - 16 < 0 ? 0 : k - 16, hi = k + 16 >= F_CANDS ? F_CANDS - 1 : k + 16;
            for (j = lo; j <= hi; j++) {
                float v = a[j] - 0.012f * (float)abs(j - k);
                if (v > m)
                    m = v, w = j;
            }
            b[k] = m + sc[h * F_CANDS + k];
            from[h * F_CANDS + k] = (short)w;
        }
    }
    {
        float *b = best + F_CANDS * ((nh - 1) & 1), top = -1e9f, sum = 0.0f;
        int kt = 0, fr;
        for (k = 0; k < F_CANDS; k++)
            if (b[k] > top)
                top = b[k], kt = k;
        for (h = nh - 1; h >= 0; h--) {
            const float *q = sc + F_CANDS * h;
            float o = 0.0f;
            sum += q[kt];
            if (kt > 0 && kt < F_CANDS - 1) {
                float c = q[kt - 1] - 2.0f * q[kt] + q[kt + 1];
                o = c < -1e-6f ? 0.5f * (q[kt - 1] - q[kt + 1]) / c : 0.0f;
                o = o < -1.0f ? -1.0f : o > 1.0f ? 1.0f : o;
            }
            l[0] = 0.0f;
            re[h % AN_FFT] = F_MIN * powf(F_STEP, (float)kt + o);  /* (a clip has far fewer than AN_FFT hops) */
            if (h)
                kt = from[h * F_CANDS + kt];
        }
        *conf = sum / (float)nh;
        for (h = 0; h < nh; h++) {  /* a stray octave: twice or half of its neighbours' usual value */
            int a = h - 10 < 0 ? 0 : h - 10, z = h + 11 > nh ? nh : h + 11;
            float m = median(re + a, z - a);
            d[h] = re[h] > 1.6f * m ? re[h] * 0.5f : re[h] < 0.62f * m ? re[h] * 2.0f : re[h];
        }
        memcpy(re, d, sizeof(float) * (size_t)nh);
        for (fr = 0; fr < nFr; fr++) {
            float at = (((float)fr + 0.5f) * HOPS / rate * fs - AN_WIN / 2) / AN_HOP, t;
            int j;
            at = at < 0.0f ? 0.0f : at > (float)(nh - 1) ? (float)(nh - 1) : at;
            j = (int)at;
            t = at - (float)j;
            f[fr] = re[j];
            if (j + 1 < nh)
                f[fr] = fabsf(re[j + 1] / re[j] - 1.0f) < 0.08f ? re[j] + (re[j + 1] - re[j]) * t : t < 0.5f ? re[j] : re[j + 1];
            f[fr] *= fs / AN_RATE;
        }
    }
    ok = 1;
out:
    free(x), free(re), free(im), free(cs), free(sn), free(win), free(l), free(d), free(sc), free(best), free(from);
    return ok;
}

static float median(const float *v, int n)
{
    float *t, m;
    int i, j;
    if (n < 1 || !(t = (float *)malloc(sizeof(float) * (size_t)n)))
        return 0.0f;
    memcpy(t, v, sizeof(float) * (size_t)n);
    for (i = n / 2, j = 1; j < n; j++) {        /* (insertion: a few hundred frames) */
        float x = t[j];
        for (i = j - 1; i >= 0 && t[i] > x; i--)
            t[i + 1] = t[i];
        t[i + 1] = x;
    }
    m = t[n / 2];
    free(t);
    return m;
}

static const float *s_sortBy;
static int byFreq(const void *a, const void *b)
{
    float x = s_sortBy[*(const short *)a], y = s_sortBy[*(const short *)b];
    return x < y ? -1 : x > y ? 1 : 0;
}

/* a layer's clips joined, tracked and sorted */
static void bodyMake(BODY *b, const ENGSRC *src, int n, int layer)
{
    int i, c, total = 0, fr = 0;
    short *part[MAXCLIP] = {0};
    int len[MAXCLIP], rate[MAXCLIP];
    float conf[MAXCLIP];
    memset(b, 0, sizeof(*b));
    for (i = c = 0; i < n && c < MAXCLIP; i++)
        if (src[i].layer == layer && src[i].wave) {
            if (!(part[c] = waveMono(src[i].wave, src[i].size, &len[c], &rate[c])))
                continue;
            if ((c && rate[c] != rate[0]) || len[c] < 8 * HOPS) {
                free(part[c]);
                part[c] = NULL;
                continue;
            }
            if (!c)
                b->gain = powf(10.0f, src[i].dB / 20.0f);
            len[c] -= len[c] % HOPS;
            total += len[c];
            c++;
        }
    b->nClip = c;
    if (!c)
        return;
    b->rate = (float)rate[0];
    b->n = total;
    b->nFr = total / HOPS;
    b->s = (short *)malloc(sizeof(short) * (size_t)(total + 8));
    b->lo = (float *)calloc((size_t)(total / 4 + 8), sizeof(float));
    b->f0 = (float *)calloc((size_t)b->nFr + 1, sizeof(float));
    b->rms = (float *)calloc((size_t)b->nFr + 1, sizeof(float));
    b->end = (unsigned char *)calloc((size_t)b->nFr + 1, 1);
    b->bin = (short *)calloc((size_t)b->nFr + 1, sizeof(short));
    if (!b->s || !b->lo || !b->f0 || !b->rms || !b->end || !b->bin) {
        for (i = 0; i < c; i++)
            free(part[i]);
        b->n = 0;
        return;
    }
    memset(b->s + total, 0, sizeof(short) * 8);
    b->pitched = 1;
    for (i = total = 0; i < c; i++) {
        int k, nf = len[i] / HOPS;
        b->clip0[i] = total;
        memcpy(b->s + total, part[i], sizeof(short) * (size_t)len[i]);
        conf[i] = 0.0f;
        if (!trackPitch(part[i], len[i], b->rate, b->f0 + fr, nf, &conf[i]) || conf[i] < CONF_MIN)
            b->pitched = 0;
        for (k = 0; k < nf; k++) {
            double e = 0.0;
            int j;
            for (j = 0; j < HOPS; j++)
                e += (double)part[i][k * HOPS + j] * part[i][k * HOPS + j];
            b->rms[fr + k] = (float)sqrt(e / HOPS) / 32768.0f;
            b->end[fr + k] = k < 1 || k > nf - 8;
        }
        fr += nf;
        total += len[i];
        free(part[i]);
    }
    b->clip0[c] = total;
    for (i = 0; i < total / 4; i++)
        b->lo[i] = ((float)b->s[4 * i] + b->s[4 * i + 1] + b->s[4 * i + 2] + b->s[4 * i + 3]) * (0.25f / 32768.0f);
    {   /* the loudness over 5 frames */
        float *t = (float *)malloc(sizeof(float) * (size_t)b->nFr);
        if (t) {
            memcpy(t, b->rms, sizeof(float) * (size_t)b->nFr);
            for (i = 0; i < b->nFr; i++) {
                float e = 0.0f;
                int j, m = 0;
                for (j = i - 2; j <= i + 2; j++)
                    if (j >= 0 && j < b->nFr)
                        e += t[j] * t[j], m++;
                b->rms[i] = sqrtf(e / (float)m);
            }
            free(t);
        }
    }
    b->ref = median(b->rms, b->nFr);
    for (i = 0; i < c; i++)
        logMsg("ENGSND:   layer %i clip %i of %i: %.1f s, pitch score %.2f%s", layer, i + 1, c, (double)len[i] / b->rate,
               (double)conf[i], conf[i] < CONF_MIN ? " (no pitch)" : "");
}

static void bodyScale(BODY *b, float k)
{
    int i;
    for (i = 0; i < b->nFr; i++)
        b->f0[i] *= k;
}

/* the frames that may be begun at, by their frequency; a faded or silent part of a clip is left out */
static void bodySort(BODY *b)
{
    int i;
    b->nBin = 0;
    for (i = 0; i < b->nFr; i++)
        if (!b->end[i] && b->rms[i] > 0.30f * b->ref)
            b->bin[b->nBin++] = (short)i;
    s_sortBy = b->f0;
    qsort(b->bin, (size_t)b->nBin, sizeof(short), byFreq);
    if (b->nBin < 4) {
        b->n = 0;
        return;
    }
    b->fMin = b->f0[b->bin[b->nBin / 25]];
    b->fMax = b->f0[b->bin[b->nBin - 1 - b->nBin / 25]];
}

static float f0At(const BODY *b, float sec)
{
    int i = (int)(sec * b->rate / HOPS);
    return b->f0[i < 0 ? 0 : i >= b->nFr ? b->nFr - 1 : i];
}

static void bodyFree(BODY *b)
{
    free(b->s), free(b->lo), free(b->f0), free(b->rms), free(b->end), free(b->bin);
    memset(b, 0, sizeof(*b));
}

static void *s_anLock;              /* one analysis at a time (qsort's key) */

static unsigned analyse(void *arg)
{
    ENGSET *s = (ENGSET *)arg;
    BODY *on = &s->b[EL_ON];
    int i, ok;
    platMutexLock(s_anLock);
    for (i = 0; i < EL_LAYERS; i++)
        bodyMake(&s->b[i], s->src, s->nSrc, i);
    ok = on->n > 0 && on->pitched;
    if (ok) {
        float ref = median(on->f0, on->nFr), clipS = (float)(on->clip0[1]) / on->rate;
        /* the same octave everywhere */
        for (i = 0; i < EL_LAYERS; i++)
            if (i != EL_ON && s->b[i].n && s->b[i].pitched) {
                float m = median(s->b[i].f0, s->b[i].nFr), hi = i == EL_IDLE ? 0.95f : 1.45f;
                while (m > hi * ref)
                    bodyScale(&s->b[i], 0.5f), m *= 0.5f;
                while (m < 0.48f * ref)
                    bodyScale(&s->b[i], 2.0f), m *= 2.0f;
            }
        for (i = 0; i < EL_LAYERS; i++)
            if (s->b[i].n)
                bodySort(&s->b[i]);
        s->idle = s->b[EL_IDLE].n && s->b[EL_IDLE].pitched ? median(s->b[EL_IDLE].f0, s->b[EL_IDLE].nFr) : on->fMin * 0.8f;
        /* the gears at the original's own entries into the recording (0x573ad8); a recording without them (a mod's
         * plain one) gets even gears over its range */
        for (i = 0; i < 4; i++) {
            float a = (float)g_carSndAccelEntry[i] * 0.001f, e = i < 3 ? (float)g_carSndAccelEntry[i + 1] * 0.001f : 9.7f;
            if (clipS > a + 0.6f) {     /* its highest revs, and the lowest from the change on up to them */
                float t, tHi = a, z = e < clipS - 0.1f ? e : clipS - 0.1f;
                s->gearHi[i] = 0.0f;
                for (t = a + 0.3f * (z - a); t < z; t += 0.02f)
                    if (f0At(on, t) > s->gearHi[i])
                        s->gearHi[i] = f0At(on, t), tHi = t;
                s->gearLo[i] = s->gearHi[i];
                for (t = a + 0.06f; t < tHi; t += 0.02f)
                    if (f0At(on, t) < s->gearLo[i])
                        s->gearLo[i] = f0At(on, t);
            } else
                s->gearLo[i] = s->gearHi[i] = 0.0f;
            if (!(s->gearHi[i] > 1.03f * s->gearLo[i]) || s->gearHi[i] > 1.9f * s->gearLo[i]) {
                s->gearLo[i] = on->fMin + (on->fMax - on->fMin) * (0.10f + 0.12f * (float)i);
                s->gearHi[i] = on->fMax * (1.0f - 0.02f * (float)i);
            }
        }
        if (on->nClip > 1) {        /* the last gear ends at the full-revs recording's */
            float top = f0At(on, (float)(on->clip0[1] + (on->n - on->clip0[1]) / 4) / on->rate);
            if (top > 1.03f * s->gearLo[3] && top < 1.5f * s->gearHi[3])
                s->gearHi[3] = top;
        }
        if (s->b[EL_REV].n && s->b[EL_REV].pitched) {
            BODY *r = &s->b[EL_REV];        /* (the same engine in reverse: a frame far outside the revs seen in the
                                             * gears is an octave off, motor_h_reverse's middle) */
            float top = s->gearHi[0], cap;
            for (i = 1; i < 4; i++)
                top = s->gearHi[i] > top ? s->gearHi[i] : top;
            for (i = 0; i < r->nFr; i++)
                if (r->f0[i] > 1.25f * top)
                    r->f0[i] *= 0.5f;
                else if (r->f0[i] < 0.75f * s->idle)
                    r->f0[i] *= 2.0f;
            bodySort(r);
            cap = 1.1f * s->gearHi[0];
            s->revLo = r->fMin, s->revHi = r->fMax < cap ? r->fMax : cap;
            if (!r->n || !(s->revHi > s->revLo))
                s->revLo = s->gearLo[0], s->revHi = s->gearHi[0];
        }
        else
            s->revLo = s->gearLo[0], s->revHi = s->gearHi[0];
        logMsg("ENGSND: %s: idle %.0f Hz; gears %.0f-%.0f, %.0f-%.0f, %.0f-%.0f, %.0f-%.0f Hz; reverse %.0f-%.0f Hz", s->key,
               s->idle, s->gearLo[0], s->gearHi[0], s->gearLo[1], s->gearHi[1], s->gearLo[2], s->gearHi[2], s->gearLo[3],
               s->gearHi[3], s->revLo, s->revHi);
    } else
        logMsg("ENGSND: %s: no engine pitch found, the recordings are played as in the original", s->key);
    for (i = 0; i < s->nSrc; i++) {
        free((void *)s->src[i].wave);
        s->src[i].wave = NULL;
    }
    platMutexUnlock(s_anLock);
    s->state = ok ? 1 : -1;
    return 0;
}

/* ---- the sets ---- */
static ENGSET *s_set[SETS];
static unsigned s_use;

static void setDestroy(int i)
{
    int k;
    if (s_set[i]->thread)
        platThreadJoin(s_set[i]->thread);
    for (k = 0; k < EL_LAYERS; k++)
        bodyFree(&s_set[i]->b[k]);
    free(s_set[i]);
    s_set[i] = NULL;
}

ENGSET *engSetFind(const char *key)
{
    int i;
    for (i = 0; i < SETS; i++)
        if (s_set[i] && !strcmp(s_set[i]->key, key)) {
            s_set[i]->refs++;
            s_set[i]->used = ++s_use;
            return s_set[i];
        }
    return NULL;
}

ENGSET *engSetMake(const char *key, const ENGSRC *src, int n)
{
    ENGSET *s;
    int i, at = -1;
    for (i = 0; i < SETS && at < 0; i++)
        if (!s_set[i])
            at = i;
    if (at < 0) {                   /* the unused one used longest ago makes room */
        for (i = 0; i < SETS; i++)
            if (!s_set[i]->refs && (at < 0 || s_set[i]->used < s_set[at]->used))
                at = i;
        if (at < 0)
            return NULL;
        setDestroy(at);
    }
    if (!s_anLock)
        s_anLock = platMutexCreate();
    if (!(s = (ENGSET *)calloc(1, sizeof(*s))))
        return NULL;
    strncpy(s->key, key, sizeof(s->key) - 1);
    for (i = 0; i < n && s->nSrc < EL_LAYERS * MAXCLIP; i++) {
        unsigned char *c = src[i].wave ? (unsigned char *)malloc(src[i].size) : NULL;
        if (!c)
            continue;
        memcpy(c, src[i].wave, src[i].size);
        s->src[s->nSrc] = src[i];
        s->src[s->nSrc].name = NULL;
        s->src[s->nSrc++].wave = c;
    }
    s->refs = 1;
    s->used = ++s_use;
    s_set[at] = s;
    if (!(s->thread = platThreadCreate(analyse, s)))
        analyse(s);
    return s;
}

int engSetReady(ENGSET *s)
{
    return s ? s->state : -1;
}

void engSetWait(ENGSET *s)
{
    if (s && s->thread) {
        platThreadJoin(s->thread);
        s->thread = NULL;
    }
}

void engSetFree(ENGSET *s)
{
    if (s && s->refs > 0)
        s->refs--;
}

void engSetFlush(void)
{
    int i;
    for (i = 0; i < SETS; i++)
        if (s_set[i] && !s_set[i]->refs)
            setDestroy(i);
}

void engGears(ENGSET *s, float *lo, float *hi, float *idle)
{
    memcpy(lo, s->gearLo, sizeof(float) * 4);
    memcpy(hi, s->gearHi, sizeof(float) * 4);
    *idle = s->idle;
}

/* ---- the car (the game's frame) ---- */

ENGINE *engCreate(ENGSET *s, unsigned seed)
{
    ENGINE *e;
    if (!s || s->state != 1 || !(e = (ENGINE *)calloc(1, sizeof(*e))))
        return NULL;
    e->set = s;
    e->rnd = seed * 7919u + 12345u;
    e->freq = s->idle;
    e->tFreq = s->idle;
    e->tMaster = 1.0f;
    return e;
}

void engFree(ENGINE *e)
{
    free(e);
}

void engLevels(ENGINE *e, float gain)
{
    e->tMaster = gain;
}

static float clamp01(float x)
{
    return x < 0.0f ? 0.0f : x > 1.0f ? 1.0f : x;
}

static float toward(float a, float b, float dt, float tau)
{
    return a + (b - a) * (1.0f - expf(-dt / tau));
}

void engControl(ENGINE *e, const ENGIN *in, float dt)
{
    const ENGSET *s = e->set;
    const BODY *b = s->b;
    static const float upAt[4] = {10.0f, 26.0f, 35.0f, TOP_KMH};     /* the original's bands 0x573af8, km/h */
    float top = s->gearHi[0], drive, want, load, tau, idleW, w[EL_LAYERS], thr = clamp01(in->throttle), onW, offW;
    int i, g = e->gear, was = g, driven = thr > 0.02f && !in->brake;
    for (i = 1; i < 4; i++)
        if (s->gearHi[i] > top)
            top = s->gearHi[i];
    e->airTime = in->air ? e->airTime + dt : 0.0f;
    /* the wheels turn the engine: over the ground's speed when they spin */
    drive = in->speed;
    if (!in->air && in->wheel > drive && driven)
        drive += (in->wheel - drive) * clamp01(0.35f + in->spin);
    /* the gear */
    if (in->reverse)
        g = 0;
    else if (!in->air) {
        while (g < 3 && drive > upAt[g])
            g++;
        while (g > 0 && drive < upAt[g - 1] - DOWN_KMH)
            g--;
    }
    if (g != was && !in->reverse && !in->air && driven)
        e->shift = SHIFT_LIFT;
    e->gear = g;
    e->shift -= dt;
    if (!in->on)
        want = s->idle, tau = 0.25f;
    else if (e->airTime > 0.06f) {  /* nothing holds the wheels: up with the throttle, down without */
        want = driven ? s->idle + (top * SPIN_REVS - s->idle) * (0.45f + 0.55f * thr) : s->idle * 1.05f;
        tau = driven ? 0.22f : 0.55f;
    } else if (in->reverse) {
        want = s->revLo + (s->revHi - s->revLo) * clamp01(drive / 18.0f);
        if (drive < 3.0f)
            want = s->idle + (want - s->idle) * clamp01(0.4f + drive / 5.0f) * (driven ? 1.0f : 0.5f);
        tau = 0.09f;
    } else {
        float v0 = g ? upAt[g - 1] : 0.0f, x = (drive - v0) / (upAt[g] - v0);
        x = x < -0.35f ? -0.35f : x > 1.3f ? 1.3f : x;
        want = s->gearLo[g] + (s->gearHi[g] - s->gearLo[g]) * x;
        if (g == 0) {               /* the clutch: from idle, with the throttle at once at the recording's own start */
            float roll = s->idle + (s->gearHi[0] - s->idle) * clamp01(x);
            float slip = s->idle + (s->gearLo[0] - s->idle) * sqrtf(thr);
            want = driven ? (slip > roll ? slip : roll) + (want - s->gearLo[0]) * thr * 0.5f * clamp01(x) : roll;
        }
        if (want > top * SPIN_REVS)
            want = top * SPIN_REVS;
        tau = e->shift > 0.0f ? 0.10f : want > e->freq ? 0.055f : 0.085f;
    }
    if (want < s->idle * 0.96f)
        want = s->idle * 0.96f;
    e->freq = toward(e->freq, want, dt, tau);
    /* the load */
    load = driven && in->on ? 0.30f + 0.70f * thr : 0.0f;
    if (e->shift > 0.0f)
        load *= 0.25f;
    if (in->boost && in->on)
        load = 1.0f;
    if (load < 0.1f && e->load > 0.6f && e->freq > s->idle * 1.25f)
        e->tBurble = 1.0f;          /* the throttle lifted at high revs */
    e->load = toward(e->load, load, dt, load > e->load ? 0.035f : 0.060f);
    /* the layers */
    memset(w, 0, sizeof(w));
    idleW = clamp01((s->idle * 1.28f - e->freq) / (s->idle * 0.22f));
    onW = sqrtf(clamp01(e->load));
    offW = sqrtf(clamp01(1.0f - e->load));
    w[EL_IDLE] = b[EL_IDLE].n ? idleW * offW : 0.0f;
    w[EL_OFF] = b[EL_OFF].n ? offW * sqrtf(1.0f - idleW) : 0.0f;
    if (!b[EL_IDLE].n && !b[EL_OFF].n)
        w[EL_ON] = 0.35f * offW;    /* (an AI car: one recording for everything) */
    if (in->reverse && b[EL_REV].n)
        w[EL_REV] = onW;
    else
        w[EL_ON] += onW;
    if (in->air && b[EL_AIR].n) {
        float a = clamp01((e->airTime - 0.05f) / 0.15f);
        w[EL_AIR] = w[EL_ON] * a;
        w[EL_ON] *= 1.0f - a;
    }
    if (b[EL_SPIN].n && !in->air) {
        float a = clamp01(in->spin) * onW;
        w[EL_SPIN] = a;
        w[EL_ON] *= sqrtf(1.0f - 0.6f * a);
    }
    if (b[EL_BOOST].n)
        w[EL_BOOST] = in->boost && in->on ? 1.0f : 0.0f;
    for (i = 0; i < EL_LAYERS; i++)
        e->tGain[i] = in->on ? w[i] : 0.0f;
    e->tFreq = e->freq;
    e->tLoad = e->load;
}

/* ---- the sound (the mixer's thread) ---- */

static float bodyAt(const BODY *b, double pos)
{
    int i = (int)pos;
    float t = (float)(pos - i), p0, p1, p2, p3, m, k, p, q;
    if (i < 1)
        i = 1;
    if (i > b->n - 3)
        i = b->n - 3;
    p0 = b->s[i - 1], p1 = b->s[i], p2 = b->s[i + 1], p3 = b->s[i + 2];
    m = 0.5f * (p2 - p0), k = 0.5f * (p3 - p1);
    p = 2.0f * (p1 - p2) + m + k, q = 3.0f * (p2 - p1) - 2.0f * m - k;
    return (((p * t + q) * t + m) * t + p1) * (1.0f / 32768.0f);
}

static float frameVal(const float *v, const BODY *b, double pos)
{
    float x = (float)(pos / HOPS) - 0.5f, t;
    int i;
    x = x < 0.0f ? 0.0f : x > (float)(b->nFr - 1) ? (float)(b->nFr - 1) : x;
    i = (int)x;
    if (i > b->nFr - 2)
        return v[b->nFr - 1];
    t = x - (float)i;
    if (fabsf(v[i + 1] - v[i]) > 0.12f * fabsf(v[i]) && v == b->f0)
        return t < 0.5f ? v[i] : v[i + 1];
    return v[i] + (v[i + 1] - v[i]) * t;
}

static float bend(const BODY *b, double pos, float f)
{
    float r;
    if (!b->pitched)
        return 1.0f;
    r = f / frameVal(b->f0, b, pos);
    return r < 0.4f ? 0.4f : r > 2.5f ? 2.5f : r;
}

static float level(const BODY *b, double pos)
{
    float r = frameVal(b->rms, b, pos), g = b->ref / (r > 0.02f * b->ref ? r : 0.02f * b->ref);
    g = powf(g, 0.8f);              /* (most of the recording's own swelling evened out: the car makes it now) */
    return g > 2.2f ? 2.2f : g < 0.4f ? 0.4f : g;
}

/* a place with the revs f, other than the present one; -1 none */
static int placeFor(ENGINE *e, const BODY *b, float f, double now)
{
    int lo = 0, hi = b->nBin, a, z, i, best = -1, frNow = (int)(now / HOPS), tries;
    float c = f < b->fMin ? b->fMin : f > b->fMax ? b->fMax : f, w = 1.012f, bd = -1.0f;
    if (!b->pitched)
        a = 0, z = b->nBin;
    else {
        while (lo < hi) {
            int m = (lo + hi) / 2;
            if (b->f0[b->bin[m]] < c)
                lo = m + 1;
            else
                hi = m;
        }
        for (a = z = lo; z - a < 10 && w < 1.10f; w *= 1.01f) {
            while (a > 0 && b->f0[b->bin[a - 1]] > c / w)
                a--;
            while (z < b->nBin && b->f0[b->bin[z]] < c * w)
                z++;
        }
        if (z <= a)
            a = lo > 0 ? lo - 1 : 0, z = a + 1;
    }
    /* of a few drawn at random, the one farthest from here (nothing is heard twice in a row). The recording of the full
     * revs (motor_engine: a whine at 2.5 kHz, 19 dB over its neighbours) only in the last gear, as the original plays it */
    for (tries = 0; tries < 9; tries++) {
        float d;
        i = b->bin[a + (int)(frnd(&e->rnd) * (float)(z - a)) % (z - a)];
        d = fabsf((float)(i - frNow));
        if (d > 24.0f)
            d = 24.0f + frnd(&e->rnd);
        if (b == &e->set->b[EL_ON] && b->nClip > 1 && e->gear < 3 && i * HOPS >= b->clip0[1])
            d -= 100.0f;
        if (best < 0 || d > bd)
            bd = d, best = i;
    }
    return best;
}

/* the new place moved within a period to where it goes on from the old one best */
static double fit(const BODY *b, double from, double to, float period)
{
    const float *x = b->lo;
    int n = (int)(period * 2.5f / 4.0f), lag, bestLag = 0, i, half = (int)(period / 8.0f + 1.0f), a = (int)(from / 4.0), c = (int)(to / 4.0);
    float best = -2.0f;
    if (n > 400)
        n = 400;
    if (a + n >= b->n / 4 || c - half < 0 || c + half + n >= b->n / 4)
        return to;
    for (lag = -half; lag <= half; lag++) {
        float xy = 0.0f, yy = 1e-9f;
        for (i = 0; i < n; i += 2) {
            float y = x[c + lag + i];
            xy += x[a + i] * y;
            yy += y * y;
        }
        xy /= sqrtf(yy);
        if (xy > best)
            best = xy, bestLag = lag;
    }
    /* to the sample */
    {
        int c2 = (int)to + bestLag * 4, a2 = (int)from, m = 0;
        best = -1e30f;
        for (lag = -4; lag <= 4; lag++) {
            double xy = 0.0, yy = 1.0;
            for (i = 0; i < 4 * n; i += 3) {
                float y = b->s[c2 + lag + i];
                xy += (double)b->s[a2 + i] * y;
                yy += (double)y * y;
            }
            xy /= sqrt(yy);
            if ((float)xy > best)
                best = (float)xy, m = lag;
        }
        return (double)(c2 + m) + (from - (double)a2);
    }
}

static int clipLeft(const BODY *b, double pos)      /* samples to the end of the clip */
{
    int i;
    for (i = 0; i < b->nClip; i++)
        if (pos < (double)b->clip0[i + 1])
            return b->clip0[i + 1] - (int)pos;
    return 0;
}

static void move(ENGINE *e, READER *r, const BODY *b, float f)
{
    int fr = placeFor(e, b, f, r->pos);
    double to;
    if (fr < 0)
        return;
    to = (double)fr * HOPS + frnd(&e->rnd) * HOPS * 0.5;
    if (r->live) {
        to = fit(b, r->pos, to, b->rate / (b->pitched ? frameVal(b->f0, b, to) : 100.0f));
        r->old = r->pos;
        r->gB = r->gA;
        r->fade = 1.0f;
        e->jumps++;
    }
    r->pos = to;
    r->gA = level(b, to);
    r->since = 0.0f;
    r->live = 1;
}

static void layer(ENGINE *e, int id, float *out, int n, float f)
{
    READER *r = &e->r[id];
    const BODY *b = &e->set->b[id];
    float g0 = r->gain, g1, k = (float)n / OUT_RATE, ra, rb = 0.0f, la0, la1, lb = 0.0f, step, bd;
    int i;
    if (!b->n)
        return;
    g1 = g0 + (e->tGain[id] - g0) * (1.0f - expf(-k / 0.018f));
    if (g1 < 0.0005f && e->tGain[id] < 0.0005f)
        g1 = 0.0f;
    r->gain = g1;
    if (g0 <= 0.0f && g1 <= 0.0f) {
        r->live = 0;                /* (begins anew where the revs are) */
        r->fade = 0.0f;
        return;
    }
    if (!r->live)
        move(e, r, b, f);
    r->since += k;
    ra = bend(b, r->pos, f);
    bd = fabsf(ra - 1.0f);
    if (r->fade <= 0.0f && r->since > JUMP_MIN) {
        int left = clipLeft(b, r->pos), need = (int)(b->rate * 0.12f);
        /* is a better place to be had? (beyond the recorded revs only bending helps) */
        float c = f < b->fMin ? b->fMin : f > b->fMax ? b->fMax : f, could = b->pitched ? fabsf(f / c - 1.0f) : 0.0f;
        if (left < need || bd > could + BEND_MAX || b->rms[(int)(r->pos / HOPS) < b->nFr ? (int)(r->pos / HOPS) : b->nFr - 1] < 0.25f * b->ref) {
            move(e, r, b, f);
            ra = bend(b, r->pos, f);
        }
    }
    la0 = r->gA;
    la1 = r->gA = r->gA + (level(b, r->pos) - r->gA) * (1.0f - expf(-k / 0.05f));
    if (r->fade > 0.0f) {
        rb = bend(b, r->old, f) * b->rate / OUT_RATE;
        lb = r->gB;
    }
    if (id == EL_ON || (id == EL_REV && e->tGain[EL_ON] < 0.1f))
        e->srcF = frameVal(b->f0, b, r->pos);
    ra *= b->rate / OUT_RATE;
    step = 1.0f / (FADE_S * OUT_RATE);
    for (i = 0; i < n; i++) {
        float t = (float)(i + 1) / (float)n, v = bodyAt(b, r->pos) * (la0 + (la1 - la0) * t);
        r->pos += ra;
        if (r->fade > 0.0f) {       /* raised cosine; the two agree in phase, so their sum keeps its level */
            float x = 0.5f - 0.5f * cosf(PI * r->fade);
            v += (bodyAt(b, r->old) * lb - v) * x;
            r->old += rb;
            r->fade -= step;
        }
        out[i] += v * (g0 + (g1 - g0) * t) * b->gain;
    }
    if (r->pos > b->n - 8)
        r->live = 0;
}

void engRender(void *engine, float *mono, int frames)
{
    ENGINE *e = (ENGINE *)engine;
    float hi[64], lo[64];
    memset(mono, 0, sizeof(float) * (size_t)frames);
    if (!e->begun) {
        e->f1 = e->f2 = e->tFreq;
        e->l1 = e->tLoad;
        e->begun = 1;
    }
    while (frames > 0) {
        int n = frames > 64 ? 64 : frames, i, k;
        float dt = (float)n / OUT_RATE, a = 1.0f - expf(-dt / 0.010f), f, idle, c0, g, m0, m1, open, a1, a2, a3, b0;
        e->f1 += (e->tFreq - e->f1) * a;            /* the frames' steps rounded off */
        e->f2 += (e->f1 - e->f2) * a;
        e->l1 += (e->tLoad - e->l1) * a;
        /* nothing runs perfectly even: a slow wander, larger at idle */
        if ((e->wobLeft -= dt) < 0.0f) {
            e->wobLeft = 0.05f + 0.16f * frnd(&e->rnd);
            e->wobT = frnd(&e->rnd) * 2.0f - 1.0f;
            e->ampT = frnd(&e->rnd) * 2.0f - 1.0f;
        }
        e->wob += (e->wobT - e->wob) * (1.0f - expf(-dt / 0.09f));
        e->amp += (e->ampT - e->amp) * (1.0f - expf(-dt / 0.07f));
        idle = clamp01((e->set->idle * 1.35f - e->f2) / (e->set->idle * 0.35f));
        f = e->f2 * (1.0f + e->wob * (0.004f + 0.010f * idle));
        memset(hi, 0, sizeof(float) * (size_t)n);
        memset(lo, 0, sizeof(float) * (size_t)n);
        layer(e, EL_ON, hi, n, f);
        layer(e, EL_REV, hi, n, f);
        layer(e, EL_AIR, hi, n, f);
        layer(e, EL_IDLE, lo, n, f);
        layer(e, EL_OFF, lo, n, f);
        /* the lifted throttle's burble: single firings stand out, dying away */
        if (e->tBurble > 0.0f) {
            e->burble = 1.0f;
            e->tBurble = 0.0f;
        }
        if (e->burble > 0.02f) {
            float inc = f / OUT_RATE;
            for (i = 0; i < n; i++) {
                e->phase += inc;
                if (e->phase >= 1.0) {
                    e->phase -= 1.0;
                    e->burbN = frnd(&e->rnd) < 0.22f ? 0.4f + 0.6f * frnd(&e->rnd) : 0.0f;
                }
                {
                    float w = 0.5f - 0.5f * cosf(2.0f * PI * (float)e->phase);
                    lo[i] *= 1.0f + 0.9f * e->burble * e->burbN * w;
                }
            }
            e->burble *= expf(-dt / 0.35f);
        }
        /* the load opens the exhaust: a low-pass over the layer under load */
        open = 2600.0f * powf(6.0f, clamp01(e->l1));
        g = tanf(PI * (open > 15000.0f ? 15000.0f : open) / OUT_RATE);
        a1 = 1.0f / (1.0f + g * (g + 1.41421356f)), a2 = g * a1, a3 = g * a2;
        for (i = 0; i < n; i++) {
            float v3 = hi[i] - e->z2, v1 = a1 * e->z1 + a2 * v3, v2 = e->z2 + a2 * e->z1 + a3 * v3;
            e->z1 = 2.0f * v1 - e->z1;
            e->z2 = 2.0f * v2 - e->z2;
            lo[i] += v2 + 0.18f * (hi[i] - v2);
        }
        if (fabsf(e->z1) < 1e-15f)
            e->z1 = 0.0f;
        if (fabsf(e->z2) < 1e-15f)
            e->z2 = 0.0f;
        layer(e, EL_SPIN, lo, n, f);
        layer(e, EL_BOOST, lo, n, f);
        /* louder with the revs, as the recording is */
        c0 = (e->f2 - e->set->idle) / (e->set->gearHi[0] - e->set->idle + 1.0f);
        b0 = (0.80f + 0.22f * (c0 < 0.0f ? 0.0f : c0 > 1.3f ? 1.3f : c0)) * (1.0f + 0.05f * e->amp);
        m0 = e->master;
        m1 = e->master = m0 + (e->tMaster * b0 - m0) * (1.0f - expf(-dt / 0.02f));
        for (k = 0; k < n; k++)
            mono[k] = lo[k] * (m0 + (m1 - m0) * (float)(k + 1) / (float)n);
        mono += n;
        frames -= n;
    }
}

void engInfo(ENGINE *e, ENGINFO *i)
{
    int k;
    i->freq = e->f2;
    i->load = e->l1;
    for (k = 0; k < EL_LAYERS; k++)
        i->gain[k] = e->r[k].gain;
    i->src = e->srcF;
    i->gear = e->gear + 1;
    i->jumps = e->jumps;
}
