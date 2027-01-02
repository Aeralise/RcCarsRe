/* The added ambience ([Sound] Ambience) and the weather's sounds (WeatherSound); new code, not in the original
 * (2026-12-29; include\sndfx.h).
 *
 * Everything the game has a recording of is cut from the player's own files (mods' replacements included) while the map
 * runs: a "clip" is a band of a file (high-pass, low-pass), read in passes of 5 .. 11 s from ever new places, each faded
 * into the next, so that no loop is heard. Nothing is made by formula (the user, 2026-12-29: the made crickets, drips
 * and snow sounded mechanical): what no file has is silent, until a mod gives it.
 *
 *   birds       the level's own ground noise (noise1, 2, 4) above 3 kHz: its birds, from two places in the world, by day
 *   wind        the ground noise's lows (noise1 under 500 Hz) with gusts, by the height, the open sky and the weather
 *   hum         a town level's ground noise (noise3) under 700 Hz, far away
 *   gulls       seagull, one at a time and far off, on levels with a sea
 *   water       water_stream at running water the level gave no sound to
 *   rain_*      water_stream (its single drops) by what the rain falls on near the listener: hard ground, soft ground,
 *               water, the car's body; water_fall's lows as the roof overhead
 *   drip        single drops cut out of water_stream (the ones that stand clear of the others), under a roof
 *   snow_creak  car_surf_gravel (300 .. 2600 Hz, slowed): the crunch under the player's tyres
 *   wheel_roll, wheel_splash   car_surf_water / car_hit_water (short pieces): the wheels in Rain3D's puddles, by the
 *               speed and the water under them (nrainWheelWater): the player's car and the two nearest others
 *   roof_drip   the same single drops where the roofs' edges drip (nrainDripNear), as often as they do; big drops
 *               (the weather's sizeMean) rarer, lower and louder. Both only in native renderer with Rain3D=1 (WeatherSound)
 *   crickets    only from a mod: no game file has insects
 * The original plays the ground noise only up to 5 km/h: birds, wind and hum stand back while it is heard. */
#define COBJMACROS
#include <windows.h>
#include <mmsystem.h>
#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "modern.h"
#include "collide.h"
#include "r3dscene.h"
#include "carphys.h"
#include "racers.h"
#include "race.h"
#include "water.h"
#include "weather.h"
#include "sndmix.h"
#include "sndpriv.h"
#include "sndfx.h"
#ifdef RC_NATIVE_RENDER
#include "../native/nrain.h"
#endif

/* ---- tuning: levels in dB (rms of the band at Ambience / WeatherSound = 1; the engine is about -18) ---- */
#define DB_BIRDS (-35.0f)
#define DB_WIND (-37.0f)            /* a calm level place; up to +14 by height and storm */
#define DB_HUM (-38.0f)
#define DB_GULL (-33.0f)
#define DB_WATER (-33.0f)
#define DB_HARD (-29.0f)
#define DB_SOFT (-31.0f)
#define DB_ONWATER (-30.0f)
#define DB_CAR (-31.0f)
#define DB_ROOF (-33.0f)
#define DB_DRIP (-26.0f)            /* a drop's peak */
#define DB_CREAK (-31.0f)
#define DB_ROLL (-16.0f)             /* a wheel throwing all it can */
#define DB_SPLASH (-12.0f)
#define DB_EAVE (-23.0f)            /* a middling drop's peak at 1.5 m */
#define EAVE_MOST 5.0f              /* drops a second heard one by one at most, */
#define EAVE_HALF 30.0f             /* .. of a total of all edges in view (up to 100) of this scale */
#define DB_CRICKET (-38.0f)         /* a mod's */
#define CUTS 8                      /* drops used */
#define CUT_MIN 2.8f                /* a drop this many times over what is around it */
#define FADE_S 1.6f                 /* a layer comes and goes */
#define SURF_RANGE 9.0f             /* m, what the rain falls on */

enum { C_BIRD1, C_BIRD2, C_WIND, C_HUM, C_GULL, C_WATER, C_HARD, C_SOFT, C_ONWATER, C_CAR, C_ROOF, C_CLIPS,
       G_CRICKET1 = C_CLIPS, G_CRICKET2, G_DRIP1, G_DRIP2, G_CREAK,
       W_ROLL, W_ROLL3 = W_ROLL + 2, W_SPLASH, W_SPLASH3 = W_SPLASH + 2, W_EAVE, W_EAVE3 = W_EAVE + 2, LAYERS };

typedef struct CLIP {
    short *pcm;
    int shared;                     /* another layer's */
    char file[24];                  /* the game file it is from, "" a mod's */
    int n;
    float rate, fs;                 /* the file's against 48 kHz; its own */
    float hp, lp;                   /* the filters' coefficients (0: none) */
    float norm;                     /* linear, brings the band to 0 dB rms */
    int event;                      /* single calls with rests, not a carpet */
    int cut[CUTS], nCut, last;      /* (single drops) their places; the last one played */
    float pre, len, out, rLo, rHi;  /* a piece: s before its place, s after it, its fade out; its pitch */
    int trig, fired;                /* a piece only when the game says so: */
    volatile int fire;              /* .. counted up */
    volatile float speed;           /* by the game: the tyres' */
    float spd;
    volatile float gapMin, gapMax;
    /* the reader (the mixer's thread) */
    unsigned rnd;
    double pos[2], end[2];
    float step[2], w;               /* w: the fade between the two passes, 0 .. 1 */
    int cur, fading, wait;
    float h1, h2, l1, l2;
} CLIP;

typedef struct LAYER {
    SNDLIVE *v;
    CLIP c;
    float dB, now;                  /* its level; faded 0 .. 1 */
    float pos[3];
    int placed, seated, tried;
} LAYER;

static LAYER s_l[LAYERS];
static int s_setup;                 /* the map's layers are made (one clip a frame) */
static unsigned s_rnd = 777;
static char s_noise[32];            /* the level's ground noise */
static int s_sea;
static float s_waterPos[3], s_waterAge, s_waterOwed, s_surfOwed, s_gust, s_gustT, s_gustIn, s_muffle = SMX_OPEN;
static float s_share[4], s_hits[4];     /* hard, soft, water, roof-like (wood, metal) */
static float s_logT;

static float rnd01(void)
{
    s_rnd = s_rnd * 1664525u + 1013904223u;
    return (float)(s_rnd >> 8) * (1.0f / 16777216.0f);
}

/* ---- a clip's reader (the mixer's thread) ---- */

static float cr(CLIP *c)
{
    c->rnd = c->rnd * 1664525u + 1013904223u;
    return (float)(c->rnd >> 8) * (1.0f / 16777216.0f);
}

static void passStart(CLIP *c, int k)
{
    float len = (5.0f + 6.0f * cr(c)) * 44100.0f;
    c->step[k] = c->rate * (0.97f + 0.06f * cr(c));
    if (c->nCut) {                  /* a drop: 7 ms before its peak to 140 ms after, another one than the last */
        int n = (int)(cr(c) * (float)c->nCut) % c->nCut;
        if (n == c->last)
            n = (n + 1) % c->nCut;
        c->last = n;
        c->step[k] = c->rate * (c->rLo + (c->rHi - c->rLo) * cr(c));
        c->pos[k] = (double)c->cut[n] - c->pre * c->fs;
        c->end[k] = (double)c->cut[n] + c->len * c->fs;
        return;
    }
    if (c->event || len > (float)c->n * 0.9f)
        len = c->event ? (float)c->n - 4.0f : (float)c->n * (0.5f + 0.35f * cr(c));
    c->pos[k] = c->event ? 1.0 : 1.0 + (double)cr(c) * ((float)c->n - len - 4.0f);
    c->end[k] = c->pos[k] + len;
}

static float readAt(const CLIP *c, double p)
{
    int i = (int)p;
    float f = (float)(p - i), a, b, d, e;
    const short *s;
    if (i < 1 || i + 2 >= c->n)
        return 0.0f;
    s = c->pcm + i;
    a = s[-1], b = s[0], d = s[1], e = s[2];
    return (b + 0.5f * f * (d - a + f * (2.0f * a - 5.0f * b + 4.0f * d - e + f * (3.0f * (b - d) + e - a)))) * (1.0f / 32768.0f);
}

static float band(CLIP *c, float x)
{
    if (c->hp > 0.0f) {             /* two one-pole stages each way */
        c->h1 += (x - c->h1) * c->hp;
        x -= c->h1;
        c->h2 += (x - c->h2) * c->hp;
        x -= c->h2;
    }
    if (c->lp > 0.0f) {
        c->l1 += (x - c->l1) * c->lp;
        c->l2 += (c->l1 - c->l2) * c->lp;
        x = c->l2;
    }
    return x;
}

static const char *s_dump;

static void clipGen(void *ctx, float *m, int frames)
{
    CLIP *c = (CLIP *)ctx;
    int i;
    for (i = 0; i < frames; i++) {
        float x;
        int k = c->cur;
        if (c->trig && c->fire != c->fired) {       /* (a new one cuts a dying one off only where that is quiet) */
            if (c->wait > 0 || c->end[k] - c->pos[k] < 0.4 * c->out * c->fs) {
                c->fired = c->fire;
                c->wait = 0;
                passStart(c, k);
            }
        }
        if (c->wait > 0) {
            c->wait--;
            m[i] = band(c, 0.0f) * c->norm;
            continue;
        }
        x = readAt(c, c->pos[k]);
        if (c->nCut) {              /* in over 3 ms, out over its last part */
            float in = (float)(c->pos[k] - (c->end[k] - (double)(c->pre + c->len) * c->fs)) / (0.003f * c->fs), out = (float)(c->end[k] - c->pos[k]) / (c->out * c->fs);
            x *= (in < 1.0f ? in : 1.0f) * (out < 1.0f ? out * out : 1.0f);
        }
        c->spd += (c->speed - c->spd) * 0.0003f;
        c->pos[k] += c->step[k] * c->spd;
        if (c->event) {
            if (c->pos[k] >= c->end[k]) {
                passStart(c, k);
                c->wait = c->trig ? 0x7fffffff : (int)(48000.0f * (c->gapMin + (c->gapMax - c->gapMin) * cr(c)));
            }
        } else if (c->fading) {     /* equal power into the next pass, 1.5 s */
            c->w += 1.0f / 72000.0f;
            x = x * (float)sqrt(1.0f - (c->w < 1.0f ? c->w : 1.0f)) + readAt(c, c->pos[!k]) * (float)sqrt(c->w);
            c->pos[!k] += c->step[!k];
            if (c->w >= 1.0f)
                c->cur = !k, c->fading = 0;
        } else if (c->end[k] - c->pos[k] < 72000.0 * c->step[k] + 8.0) {
            passStart(c, !k);
            c->fading = 1;
            c->w = 0.0f;
        }
        m[i] = band(c, x) * c->norm;
    }
    if (s_dump) {                   /* a test aid (default off): RCCARSRE_AMBDUMP=<folder>, each layer alone, raw floats */
        char p[300];
        FILE *f;
        i = (int)((LAYER *)((char *)c - offsetof(LAYER, c)) - s_l);
        _snprintf(p, sizeof(p) - 1, "%s\\layer%02i.f32", s_dump, i);
        p[sizeof(p) - 1] = 0;
        if ((f = fopen(p, "ab")) != NULL)
            fwrite(m, sizeof(float), (size_t)frames, f), fclose(f);
    }
}

static float coef(float hz, float rate)
{
    return hz > 0.0f ? 1.0f - expf(-6.2831853f * hz / rate) : 0.0f;
}

/* the layers' names: a mod's sounds\<name>.wav / .ogg / .mp3 / .au is taken, as it is, before the game's file (docs\modding: "Sounds of the surroundings and the weather") */
static const char *const s_name[LAYERS] = {"amb_birds", "amb_birds", "amb_wind", "amb_hum", "amb_gull", "amb_stream",
    "rain_hard", "rain_soft", "rain_water", "rain_car", "rain_roof", "amb_crickets", "amb_crickets", "amb_drip", "amb_drip",
    "snow_creak", "wheel_roll", "wheel_roll", "wheel_roll", "wheel_splash", "wheel_splash", "wheel_splash", "roof_drip", "roof_drip", "roof_drip"};

/* a mod's file or a game file's band as a layer; 0 when neither is there (file NULL: only a mod's) */
static int clipLoad(CLIP *c, const char *file, float hp, float lp, int event)
{
    unsigned size = 0, len, pcm = 0, rate = 0, chans = 0, bits = 0;
    const char *own = s_name[(LAYER *)((char *)c - offsetof(LAYER, c)) - s_l];
    unsigned char *d = weatherModSound(own, &size), *p, *q = NULL;
    double e = 0.0;
    int i, n, from;
    memset(c, 0, sizeof(*c));
    if (d)
        hp = lp = 0.0f;             /* (a file made for it: its whole range) */
    else if (!file)
        return 0;
    else {
        for (i = 0; i < LAYERS; i++)    /* (read once a map) */
            if (s_l[i].c.pcm && !strcmp(s_l[i].c.file, file)) {
                c->pcm = s_l[i].c.pcm, c->n = n = s_l[i].c.n, c->fs = s_l[i].c.fs, c->shared = 1;
                rate = (unsigned)c->fs;
                goto have;
            }
        if (!(d = sndGameSoundFile(file, &size)))
            return 0;
    }
    if (size > 44 && !memcmp(d, "RIFF", 4))
        for (p = d + 12; p + 8 <= d + size; p += 8 + ((len + 1) & ~1u)) {
            len = p[4] | p[5] << 8 | p[6] << 16 | (unsigned)p[7] << 24;
            if (len > (unsigned)(d + size - p - 8))
                len = (unsigned)(d + size - p - 8);
            if (!memcmp(p, "fmt ", 4) && len >= 16 && (p[8] | p[9] << 8) == 1)
                chans = p[10], rate = p[12] | p[13] << 8 | p[14] << 16, bits = p[22];
            else if (!memcmp(p, "data", 4)) {
                q = p + 8, pcm = len;
                break;
            }
        }
    if (!q || bits != 16 || !chans || !rate || (n = (int)(pcm / (2 * chans))) < 4000 ||
        !(c->pcm = (short *)memAlloc(sizeof(short) * n))) {
        memFree(d);
        return 0;
    }
    for (i = 0; i < n; i++)
        c->pcm[i] = (short)(q[i * 2 * chans] | q[i * 2 * chans + 1] << 8);
    memFree(d);
    c->n = n;
have:
    if (hp > 0.0f || lp > 0.0f)
        _snprintf(c->file, sizeof(c->file) - 1, "%s", file);
    c->pre = 0.007f, c->len = 0.14f, c->out = 0.09f, c->rLo = 0.72f, c->rHi = 1.17f;
    c->rate = (float)rate / 48000.0f;
    c->fs = (float)rate;
    c->speed = c->spd = 1.0f;
    c->last = -1;
    c->hp = coef(hp, 48000.0f), c->lp = coef(lp, 48000.0f);
    c->event = event;
    c->rnd = s_rnd += 0x9e3779b9u;
    /* the band's own loudness over 3 s from the middle (single calls: all of it) */
    from = event || n < 140000 ? 1 : n / 2 - 66000;
    for (i = 0; i < 132000 && from + i < n; i++) {
        float x = band(c, (float)c->pcm[from + i] * (1.0f / 32768.0f));
        e += x * x;
    }
    c->norm = i && e > 0.0 ? (float)(1.0 / sqrt(e / i)) : 0.0f;
    if (c->norm > 1000.0f)          /* (nothing in the band: a replaced file) */
        c->norm = 0.0f;
    c->h1 = c->h2 = c->l1 = c->l2 = 0.0f;
    passStart(c, 0);
    return 1;
}

/* the single drops of a clip: peaks that stand clear of the 80 ms before and the 50 .. 100 ms after them; 0 none */
static int cutsFind(CLIP *c)
{
    int w = (int)(0.0015f * c->fs), n = c->n / w, i, k, r = (int)(0.08f * c->fs) / w;
    float *e = (float *)memAlloc(sizeof(float) * (n + 1)), best[CUTS] = {0.0f}, peak = 0.0f;
    if (!e)
        return 0;
    c->h1 = c->h2 = c->l1 = c->l2 = 0.0f;
    for (i = 0; i < n; i++) {
        float s = 0.0f;
        for (k = 0; k < w; k++) {
            float x = band(c, (float)c->pcm[i * w + k] * (1.0f / 32768.0f));
            s += x * x;
        }
        e[i] = sqrtf(s / w);
    }
    c->nCut = 0;
    for (i = r + 8; i < n - r - 16; i++) {
        float a = 0.0f, b = 0.0f, q;
        int m = 0;
        for (k = -14; k <= 14 && e[i + k] <= e[i]; k++)
            ;
        if (k <= 14)
            continue;
        for (k = 7; k < r; k++)
            a += e[i - k], b += e[i + 26 + k * 32 / r], m++;
        q = e[i] * m / ((a > b ? a : b) + 1e-9f);
        if (q < CUT_MIN)
            continue;
        for (k = c->nCut < CUTS ? c->nCut++ : CUTS - 1; k > 0 && best[k - 1] < q; k--)
            best[k] = best[k - 1], c->cut[k] = c->cut[k - 1];
        if (k < CUTS - 1 || c->nCut < CUTS || best[k] < q)
            best[k] = q, c->cut[k] = i * w;
    }
    for (i = 0; i < c->nCut; i++)
        peak += e[c->cut[i] / w] / (float)c->nCut;
    memFree(e);
    c->norm = peak > 0.0f ? 0.5f / peak : 0.0f;         /* (the 1.5 ms rms at a drop's peak: about half of it) */
    c->h1 = c->h2 = c->l1 = c->l2 = 0.0f;
    if (c->nCut)
        passStart(c, 0);
    return c->nCut;
}

/* ---- the layers ---- */

static void place(LAYER *l, float near_, float far_, float up)
{
    const float *p = sfxListener(NULL, NULL);
    float a = 6.2831853f * rnd01(), r = near_ + (far_ - near_) * rnd01();
    if (!p)
        return;
    l->pos[0] = p[0] + r * cosf(a), l->pos[1] = p[1] + up * (0.4f + 0.6f * rnd01()), l->pos[2] = p[2] + r * sinf(a);
    l->seated = 1;
}

static void layerMake(int i, int in3d, float dB, float minD, float maxD, int role)
{
    LAYER *l = &s_l[i];
    if (!(l->v = sndLiveCreate(clipGen, &l->c, NULL, in3d)))
        return;
    l->dB = dB;
    l->placed = in3d;
    sndLiveRange(l->v, minD, maxD);
    sndLiveSrc(l->v)->role = role;
}

#ifdef RC_NATIVE_RENDER
/* a test aid (default off, captured runs only): RCCARSRE_PUDSTEM=1, the puddles' and drips' voices on the messages' stem */
static void soloOf(int i)
{
    if (s_l[i].v && sndCapOn() && getenv("RCCARSRE_PUDSTEM"))
        sndLiveSrc(s_l[i].v)->solo = 1;
}

/* the same clip for another voice (its own reading) */
static void clipCopy(int to, int from)
{
    CLIP *c = &s_l[to].c;
    *c = s_l[from].c;
    c->shared = 1;
    c->rnd = s_rnd += 0x9e3779b9u;
    c->cur = c->fading = 0;
    c->last = -1;
    c->h1 = c->h2 = c->l1 = c->l2 = 0.0f;
    passStart(c, 0);
    if (c->trig)
        c->wait = 0x7fffffff;
}
#endif

/* one layer of the map a frame (a file of a few MB each: no hitch) */
static int makeNext(void)
{
    int amb = g_modern.ambience > 0.0f, wet = 0, snow = 0, i = s_setup++;
    const WEATHERDEF *w = weatherDef();
    int birds = s_noise[0] && _stricmp(s_noise, "noise3"), night = weatherNight();
    if (g_modern.weatherSound && w)
        wet = w->rain, snow = w->snow;
    switch (i) {
    case C_BIRD1: case C_BIRD2:
        if (amb && birds && !night && !(w && (w->rain || w->snow)) && clipLoad(&s_l[i].c, s_noise, 3300.0f, 9000.0f, 0))
            layerMake(i, 1, DB_BIRDS, 9.0f, 90.0f, SFXR_AMB);
        break;
    case C_WIND:
        if ((amb || (g_modern.weatherSound && w && (w->lightning || w->snow))) && clipLoad(&s_l[i].c, "noise1", 90.0f, 480.0f, 0))
            layerMake(i, 0, DB_WIND, 1.0f, 1.0f, SFXR_AMB);
        break;
    case C_HUM:
        if (amb && s_noise[0] && !birds && clipLoad(&s_l[i].c, s_noise, 60.0f, 650.0f, 0))
            layerMake(i, 0, DB_HUM, 1.0f, 1.0f, SFXR_AMB);
        break;
    case C_GULL:
        if (amb && s_sea && !night && !(w && (w->rain || w->snow)) && clipLoad(&s_l[i].c, "seagull", 700.0f, 6000.0f, 1)) {
            s_l[i].c.gapMin = 14.0f, s_l[i].c.gapMax = 50.0f;
            s_l[i].c.wait = 48000 * 6;
            layerMake(i, 1, DB_GULL, 25.0f, 150.0f, SFXR_AMB);
        }
        break;
    case C_WATER:
        if (amb && !(w && w->freeze) && clipLoad(&s_l[i].c, "water_stream", 150.0f, 7000.0f, 0))
            layerMake(i, 1, DB_WATER, 2.0f, 25.0f, SFXR_WORLD);
        break;
    case C_HARD:
        if (wet && clipLoad(&s_l[i].c, "water_stream", 1800.0f, 11000.0f, 0))
            layerMake(i, 0, DB_HARD, 1.0f, 1.0f, SFXR_RAIN);
        break;
    case C_SOFT:
        if (wet && clipLoad(&s_l[i].c, "water_stream", 250.0f, 1500.0f, 0))
            layerMake(i, 0, DB_SOFT, 1.0f, 1.0f, SFXR_RAIN);
        break;
    case C_ONWATER:
        if (wet && !w->freeze && clipLoad(&s_l[i].c, "water_stream", 700.0f, 4500.0f, 0))
            layerMake(i, 0, DB_ONWATER, 1.0f, 1.0f, SFXR_RAIN);
        break;
    case C_CAR:                     /* (the plastic body: slower, lower drops) */
        if (wet && clipLoad(&s_l[i].c, "water_stream", 900.0f, 3200.0f, 0)) {
            s_l[i].c.rate *= 0.72f;
            layerMake(i, 1, DB_CAR, 2.5f, 14.0f, SFXR_RAIN);
        }
        break;
    case C_ROOF:
        if (wet && clipLoad(&s_l[i].c, "water_fall", 80.0f, 420.0f, 0))
            layerMake(i, 0, DB_ROOF, 1.0f, 1.0f, SFXR_AMB);
        break;
    case G_CRICKET1: case G_CRICKET2:
        if (amb && night && !(w && (w->rain || w->snow)))
            if (clipLoad(&s_l[i].c, NULL, 0.0f, 0.0f, 0))       /* (a mod's amb_crickets) */
                layerMake(i, 1, DB_CRICKET, 7.0f, 60.0f, SFXR_AMB);
        break;
    case G_DRIP1: case G_DRIP2:
        if (amb && !(w && w->freeze))
            if (clipLoad(&s_l[i].c, "water_stream", 450.0f, 6500.0f, 1)) {
                CLIP *c = &s_l[i].c;
                c->gapMin = 0.4f, c->gapMax = 5.0f;
                if (c->hp <= 0.0f)  /* (a mod's amb_drip: as it is) */
                    layerMake(i, 1, -40.0f, 3.0f, 25.0f, SFXR_WORLD);
                else if (cutsFind(c) >= 3)
                    layerMake(i, 1, DB_DRIP, 3.0f, 25.0f, SFXR_WORLD);
            }
        break;
    case G_CREAK:
        if (snow)
            if (clipLoad(&s_l[i].c, "car_surf_gravel", 300.0f, 2600.0f, 0))
                layerMake(i, 0, DB_CREAK, 1.0f, 1.0f, SFXR_WORLD);
        break;
#ifdef RC_NATIVE_RENDER
    case W_ROLL: case W_ROLL + 1: case W_ROLL3:
        if (!wet || !g_modern.rain3d)
            break;
        if (i > W_ROLL ? s_l[W_ROLL].v != NULL : clipLoad(&s_l[i].c, "car_surf_water", 250.0f, 6000.0f, 0)) {
            if (i > W_ROLL)
                clipCopy(i, W_ROLL);
            layerMake(i, 1, DB_ROLL, 3.5f, 22.0f, SFXR_WORLD);
            soloOf(i);
        }
        break;
    case W_SPLASH: case W_SPLASH + 1: case W_SPLASH3:
        if (!wet || !g_modern.rain3d)
            break;
        if (i > W_SPLASH ? s_l[W_SPLASH].v != NULL : clipLoad(&s_l[i].c, "car_hit_water", 200.0f, 7000.0f, 1)) {
            CLIP *c = &s_l[i].c;
            if (i > W_SPLASH)
                clipCopy(i, W_SPLASH);
            else {
                c->trig = 1, c->wait = 0x7fffffff;
                if (c->file[0]) {   /* (a toy's wheel: three short pieces of the car's plunge, higher) */
                    c->pre = 0.004f, c->len = 0.36f, c->out = 0.28f, c->rLo = 1.10f, c->rHi = 1.45f;
                    c->cut[0] = (int)(0.100f * c->fs), c->cut[1] = (int)(0.165f * c->fs), c->cut[2] = (int)(0.420f * c->fs);
                    c->nCut = (float)c->n > 0.80f * c->fs ? 3 : 0;
                }
            }
            layerMake(i, 1, DB_SPLASH, 3.5f, 30.0f, SFXR_WORLD);
            soloOf(i);
        }
        break;
    case W_EAVE: case W_EAVE + 1: case W_EAVE3:
        if (!wet || w->freeze || !g_modern.rain3d)
            break;
        if (i > W_EAVE ? s_l[W_EAVE].v != NULL : clipLoad(&s_l[i].c, "water_stream", 350.0f, 6500.0f, 1)) {
            if (i > W_EAVE)
                clipCopy(i, W_EAVE);
            else if (s_l[i].c.file[0] && cutsFind(&s_l[i].c) < 3)
                break;
            layerMake(i, 1, DB_EAVE, 1.5f, 18.0f, SFXR_WORLD);
            soloOf(i);
        }
        break;
#endif
    default:
        return i < LAYERS;
    }
    return 1;
}

void ambMapEnd(void)
{
    int i;
    for (i = 0; i < LAYERS; i++) {
        sndLiveFree(s_l[i].v);      /* (the voice first: the mixer no longer reads the clip) */
        if (!s_l[i].c.shared)
            memFree(s_l[i].c.pcm);
    }
    memset(s_l, 0, sizeof(s_l));
    s_setup = -1;
    s_noise[0] = 0;
    s_muffle = SMX_OPEN;
    memset(s_share, 0, sizeof(s_share));
    memset(s_hits, 0, sizeof(s_hits));
    s_waterAge = 100.0f;
}

float ambMuffle(void)
{
    return s_muffle;
}

static void go(int i, float want, float addDb, float dt)
{
    LAYER *l = &s_l[i];
    float t = want > 0.0f ? want > 1.0f ? 1.0f : want : 0.0f;
    if (!l->v)
        return;
    l->now += (t - l->now) * (1.0f - expf(-dt * 3.0f / FADE_S));
    if (l->placed && !l->seated)
        return;
    sndLiveSet(l->v, l->now > 0.004f, l->dB + addDb + 20.0f * log10f(l->now > 0.004f ? l->now : 0.004f), l->placed ? l->pos : NULL);
}

/* a placed one moves on when it is left behind, while it is not heard */
static void seat(int i, float near_, float far_, float up, float leave)
{
    LAYER *l = &s_l[i];
    const float *p = sfxListener(NULL, NULL);
    float x, z;
    if (!l->v || !p)
        return;
    x = l->pos[0] - p[0], z = l->pos[2] - p[2];
    if (!l->seated || (x * x + z * z > leave * leave && (l->now < 0.02f || x * x + z * z > 4.0f * leave * leave))) {
        place(l, near_, far_, up);
        sndLiveSrc(l->v)->fresh = 1;
    }
}

static float leftBehind(int i, float leave)
{
    const float *p = sfxListener(NULL, NULL);
    float x, z;
    if (!p || !s_l[i].seated)
        return 1.0f;
    x = s_l[i].pos[0] - p[0], z = s_l[i].pos[2] - p[2];
    return x * x + z * z > leave * leave ? 0.0f : 1.0f;
}

/* what the rain falls on: a ray down at a random place near the listener, 8 a second */
static void surfaces(const float *p, float dt)
{
    int k;
    s_surfOwed += dt * 8.0f;
    if (s_surfOwed > 2.0f)
        s_surfOwed = 2.0f;
    while (s_surfOwed >= 1.0f) {
        static const float down[3] = {0.0f, -1.0f, 0.0f};
        COLLHIT h;
        float a = 6.2831853f * rnd01(), r = SURF_RANGE * sqrtf(rnd01()), o[3], y, d;
        int kind = -1;
        s_surfOwed -= 1.0f;
        o[0] = p[0] + r * cosf(a), o[1] = p[1] + 7.0f, o[2] = p[2] + r * sinf(a);
        if (collRay(g_scene, o, down, 30.0f, COLLQ_NO_INST | COLLQ_NO_CONSTR, &h)) {
            int s = carPhysSurfaceAt(h.obj, h.face);
            kind = s == 10 ? 2 : s == 7 || s == 9 ? 3 : (s >= 1 && s <= 3) || s <= 0 || s == 4 ? 1 : 0;
        }
        if (waterLevel(o, &y, &d) && (kind < 0 || y > o[1] - h.dist))
            kind = 2;
        for (k = 0; k < 4; k++)
            s_hits[k] = s_hits[k] * 0.955f + (k == kind ? 0.045f : 0.0f);
    }
    for (k = 0; k < 4; k++)
        s_share[k] = s_hits[k];
}

/* running water without a sound of its own: a few looks a second round the listener */
static void water(const float *p, float dt)
{
    float o[3], y, d, n[3], a;
    s_waterAge += dt;
    if (!s_l[C_WATER].v)
        return;
    for (s_waterOwed += dt * 12.0f; s_waterOwed >= 1.0f; s_waterOwed -= 1.0f) {
        float r = 12.0f * sqrtf(rnd01());
        if (s_waterOwed > 3.0f)
            s_waterOwed = 3.0f;
        a = 6.2831853f * rnd01();
        o[0] = p[0] + r * cosf(a), o[1] = p[1] + 1.0f, o[2] = p[2] + r * sinf(a);
        if (!waterLevelN(o, &y, &d, n) || fabsf(n[1]) > 0.9962f)    /* (still water makes no sound: 5 degrees) */
            continue;
        o[1] = y;
        if (s_waterAge > 3.0f)
            memcpy(s_waterPos, o, sizeof(o)), s_l[C_WATER].seated = 0;
        else {                      /* the nearer places pull it: along the bank with the car */
            float e = (o[0] - p[0]) * (o[0] - p[0]) + (o[2] - p[2]) * (o[2] - p[2]);
            float w = (s_waterPos[0] - p[0]) * (s_waterPos[0] - p[0]) + (s_waterPos[2] - p[2]) * (s_waterPos[2] - p[2]);
            float k = e < w ? 0.35f : 0.03f;
            int i;
            for (i = 0; i < 3; i++)
                s_waterPos[i] += (o[i] - s_waterPos[i]) * k;
        }
        s_waterAge = 0.0f;
    }
}

#ifdef RC_NATIVE_RENDER
/* the wheels in Rain3D's puddles and the drips of the roofs' edges */
static void puddlesAndEaves(const float *p, float dt)
{
    static struct COLLOBJ *of[3];
    static float was[3][6], rest[3], strong[3], left[3];
    static float eave[3], jit[3][2];
    static int next;
    float pos[3], rate = 0.0f, all = 0.0f;
    int i, j, k;
    if (s_l[W_ROLL].v) {
        const float *m;
        struct COLLOBJ *o, *best[2] = {NULL, NULL};
        float bd[2] = {500.0f, 500.0f};     /* (22 m) */
        of[0] = racerCar(0, &m, NULL, NULL, &o) ? o : NULL;
        for (i = 1; i < 8; i++)     /* the two nearest others */
            if (racerCar(i, &m, NULL, NULL, &o) && m) {
                float d = 0.0f;
                for (k = 0; k < 3; k++)
                    d += (m[12 + k] - p[k]) * (m[12 + k] - p[k]);
                if (d < bd[0])
                    bd[1] = bd[0], best[1] = best[0], bd[0] = d, best[0] = o;
                else if (d < bd[1])
                    bd[1] = d, best[1] = o;
            }
        for (i = 0; i < 2; i++)     /* (a voice changes its car only while it is silent) */
            if (best[i] && best[i] != of[1] && best[i] != of[2])
                for (k = 1; k < 3; k++)
                    if (of[k] != best[!i] && s_l[W_ROLL + k].now < 0.01f && left[k] <= 0.0f) {
                        of[k] = best[i];
                        for (j = 0; j < 6; j++)
                            was[k][j] = 0.12f;
                        break;
                    }
        for (i = 0; i < 3; i++) {
            LAYER *r = &s_l[W_ROLL + i], *q = &s_l[W_SPLASH + i];
            const float *vel = NULL;
            float most = 0.0f, thr = 0.0f, hit = 0.0f, want, go_;
            rest[i] -= dt, left[i] -= dt;
            for (k = 0, m = NULL; of[i] && k < 8; k++)
                if (racerCar(k, &m, NULL, &vel, &o) && o == of[i])
                    break;
            if (!of[i] || k == 8 || !m) {
                of[i] = NULL;
                go(W_ROLL + i, 0.0f, 0.0f, dt * 6.0f);
                if (q->v)
                    sndLiveSet(q->v, 0, -100.0f, NULL);
                continue;
            }
            memcpy(r->pos, m + 12, 12), memcpy(q->pos, m + 12, 12);
            r->seated = q->seated = 1;
            for (j = 0; j < 6; j++) {
                float t, w = nrainWheelWater(of[i], j, &t);
                if (w < 0.05f)      /* dry for 0.12 s: the next water is a new puddle (was: s since the last water) */
                    was[i][j] = was[i][j] < 0.12f ? was[i][j] + dt : 0.12f;
                else if (was[i][j] < 0.12f)
                    was[i][j] = 0.0f;
                else if (w > 0.12f) {       /* (the depth comes up within some 0.05 s) */
                    was[i][j] = 0.0f;
                    if (t > 0.05f && t > hit)
                        hit = t;    /* this wheel goes in */
                }
                most = w > most ? w : most, thr = t > thr ? t : thr;
            }
            /* rolling: a quiet lapping when slow, the hiss with the speed; deep water is lower */
            go_ = vel ? sqrtf(vel[0] * vel[0] + vel[2] * vel[2]) - 0.15f : 0.0f;    /* (a standing one is silent) */
            go_ = go_ < 0.0f ? 0.0f : go_ > 1.0f ? 1.0f : go_;
            want = most > 0.0f ? sqrtf(0.01f * most * go_ * go_ + 0.99f * powf(thr, 1.4f)) : 0.0f;
            r->c.speed = 0.82f + 0.38f * thr - 0.14f * most;
            go(W_ROLL + i, want, 0.0f, dt * (want > r->now ? 14.0f : 5.0f));
            if (hit > 0.0f && rest[i] <= 0.0f && q->v) {
                strong[i] = hit;
                rest[i] = 0.09f + 0.10f * rnd01();
                left[i] = 0.8f;
                q->c.speed = 1.12f - 0.22f * hit;
                q->c.fire++;
            }
            if (q->v)
                sndLiveSet(q->v, left[i] > 0.0f, q->dB + 13.0f * (strong[i] - 1.0f), q->pos);
        }
    }
    if (s_l[W_EAVE].v) {
        const WEATHERDEF *w = weatherDef();
        float mean = w && w->rainSizeMean > 0.1f ? w->rainSizeMean : 1.3f, big = log2f(mean / 1.3f), on;
        int n;
        big = big < -1.0f ? -1.0f : big > 1.2f ? 1.2f : big;
        n = nrainDripNear(p, pos, &rate);
        on = n ? 1.0f : 0.0f;
        all = rate;                 /* (the single ones near by; the many far ones are the rain's own sound) */
        rate = EAVE_MOST * (1.0f - expf(-rate / EAVE_HALF)) * powf(2.0f, -0.8f * big);
        if ((eave[0] -= dt) <= 0.0f) {      /* each voice's own place along the edge, anew now and then */
            eave[0] = 0.7f;
            next = (next + 1) % 3;
            jit[next][0] = 2.4f * rnd01() - 1.2f, jit[next][1] = 2.4f * rnd01() - 1.2f;
        }
        for (i = 0; i < 3; i++) {
            LAYER *l = &s_l[W_EAVE + i];
            if (!l->v)
                continue;
            if (n) {
                float at[3], d = 0.0f;
                at[0] = pos[0] + jit[i][0], at[1] = pos[1], at[2] = pos[2] + jit[i][1];
                for (k = 0; k < 3; k++)
                    d += (at[k] - l->pos[k]) * (at[k] - l->pos[k]);
                for (k = 0; k < 3; k++)
                    l->pos[k] = !l->seated || d > 36.0f ? at[k] : l->pos[k] + (at[k] - l->pos[k]) * (1.0f - expf(-dt / 0.3f));
                l->seated = 1;
                d = 3.0f / (rate > 0.05f ? rate : 0.05f);
                l->c.gapMin = 0.2f * d, l->c.gapMax = 1.8f * d;
                l->c.speed = powf(2.0f, -0.35f * big);
            }
            go(W_EAVE + i, on, 5.0f * big, dt * 2.0f);
        }
    }
    if (sndDiag()) {
        static float t;
        if ((t += dt) >= 0.5f) {
            t = 0.0f;
            logLevel(5, "SNDPUD: roll %.2f %.2f %.2f (pitch %.2f) splashes %i %i %i (last %.2f %.2f %.2f); drips %.2f a second (of %.1f), level %.2f, "
                        "%.1f m away\n", (double)s_l[W_ROLL].now, (double)s_l[W_ROLL + 1].now, (double)s_l[W_ROLL3].now,
                     (double)s_l[W_ROLL].c.speed, s_l[W_SPLASH].c.fire, s_l[W_SPLASH + 1].c.fire, s_l[W_SPLASH3].c.fire,
                     (double)strong[0], (double)strong[1], (double)strong[2], (double)rate, (double)all, (double)s_l[W_EAVE].now,
                     (double)sqrtf((s_l[W_EAVE].pos[0] - p[0]) * (s_l[W_EAVE].pos[0] - p[0]) + (s_l[W_EAVE].pos[1] - p[1]) *
                     (s_l[W_EAVE].pos[1] - p[1]) + (s_l[W_EAVE].pos[2] - p[2]) * (s_l[W_EAVE].pos[2] - p[2])));
        }
    }
}
#endif

void ambFrame(float dt, int paused)
{
    const float *p = sfxListener(NULL, NULL);
    const WEATHERDEF *w;
    float amb = g_modern.ambience, ampDb, open = sfxOpen(), quiet, high, storm, rain = 0.0f, windDb;
    int i, ws = g_modern.weatherSound;
    if (!g_scene || !p || (amb <= 0.0f && !ws))
        return;
    if (paused || !gmRaceScreen()) {    /* (the menus after a race: its map is still there; the race stands: silent, as the original's channels) */
        for (i = 0; i < LAYERS; i++)
            if (s_l[i].v)
                sndLiveSet(s_l[i].v, 0, -100.0f, NULL);
        return;
    }
    if (s_setup < 0) {              /* a new map */
        const char *f = sndAmbientFile("ground_noise");
        float y;
        _snprintf(s_noise, sizeof(s_noise) - 1, "%s", f ? f : "");
        s_sea = waterMeanLevel(&y);
        s_setup = 0;
        s_dump = sndCapOn() ? getenv("RCCARSRE_AMBDUMP") : NULL;
        logLevel(5, "SNDAMB: ground noise \"%s\", sea %i, weather %s\n", s_noise, s_sea, weatherDef() ? weatherDef()->id : "default");
    }
    if (s_setup <= LAYERS && !makeNext())
        for (i = 0; i < LAYERS; i++)
            if (s_l[i].v)
                logLevel(5, "SNDAMB: layer %s runs%s\n", s_name[i], s_l[i].c.nCut ? " (single drops)" : "");
    w = weatherDef();
    if (ws)
        rain = weatherRainStrength();
    storm = ws && w && w->lightning ? 1.0f : 0.0f;
    ampDb = amb > 0.0f ? 20.0f * log10f(amb) : -60.0f;
    quiet = sndAmbientHeard("noise") ? 0.25f : 1.0f;    /* the level's own ground noise is heard */
    /* the wind: gusts of 1 .. 5 s, more of it on high and open ground */
    if ((s_gustIn -= dt) <= 0.0f)
        s_gustIn = 1.0f + 4.0f * rnd01(), s_gustT = rnd01();
    s_gust += (s_gustT - s_gust) * (1.0f - expf(-dt / 1.3f));
    {
        static const float down[3] = {0.0f, -1.0f, 0.0f};
        static float s_high, s_t;
        COLLHIT h;
        if ((s_t += dt) > 0.5f) {   /* the height over the ground (a jump, a cliff's edge) and over the sea */
            float y, g = collRay(g_scene, p, down, 60.0f, COLLQ_NO_INST | COLLQ_NO_CONSTR, &h) ? h.dist : 5.0f;
            s_t = 0.0f;
            s_high = (g - 0.6f) / 8.0f + (s_sea && waterMeanLevel(&y) ? (p[1] - y) / 14.0f : 0.0f);
            s_high = s_high < 0.0f ? 0.0f : s_high > 1.0f ? 1.0f : s_high;
        }
        high = s_high;
    }
    windDb = 7.0f * high + (6.0f + 5.0f * storm) * (s_gust - 0.5f);
    if (storm > 0.0f || (ws && w && w->snow))
        windDb += storm > 0.0f ? 12.0f : 5.0f;
    else
        windDb += ampDb;
    go(C_WIND, (0.12f + 0.88f * open) * (quiet < 1.0f && storm <= 0.0f ? 0.6f : 1.0f), windDb, dt);
    go(C_HUM, quiet * (0.3f + 0.7f * open), ampDb + 3.0f * (s_gust - 0.5f), dt);
    for (i = C_BIRD1; i <= C_BIRD2; i++) {
        seat(i, 10.0f, 22.0f, 6.0f, 32.0f);
        go(i, quiet * open * leftBehind(i, 32.0f), ampDb, dt);
    }
    seat(C_GULL, 30.0f, 60.0f, 16.0f, 90.0f);
    go(C_GULL, sndAmbientHeard("seagull") ? 0.0f : open * leftBehind(C_GULL, 90.0f), ampDb, dt);
    water(p, dt);
    if (s_l[C_WATER].v && s_waterAge < 3.0f) {
        memcpy(s_l[C_WATER].pos, s_waterPos, sizeof(s_waterPos));
        s_l[C_WATER].seated = 1;
    }
    go(C_WATER, s_waterAge < 1.5f && !sndAmbientHeard("water") ? 1.0f : 0.0f, ampDb, dt);
    if (rain > 0.0f || s_l[C_HARD].now > 0.004f) {
        float r = rain * (0.25f + 0.75f * open), at[3];
        CARPHYS *c = racersPlayerPhys(0);
        if (rain > 0.0f)
            surfaces(p, dt);
        go(C_HARD, r * sqrtf(s_share[0]), 0.0f, dt);
        go(C_SOFT, r * sqrtf(s_share[1]), 0.0f, dt);
        go(C_ONWATER, r * sqrtf(s_share[2]), 0.0f, dt);
        if (c && s_l[C_CAR].v) {
            mtxGetPos(c->inst->matrix, at);
            memcpy(s_l[C_CAR].pos, at, sizeof(at));
            s_l[C_CAR].seated = 1;
        }
        go(C_CAR, rain * open, 0.0f, dt);
        go(C_ROOF, rain * ((1.0f - open) + 0.4f * open * s_share[3]), 0.0f, dt);
    }
    for (i = G_CRICKET1; i <= G_CRICKET2; i++) {
        seat(i, 6.0f, 15.0f, 0.3f, 24.0f);
        go(i, open * leftBehind(i, 24.0f), ampDb, dt);
    }
    for (i = G_DRIP1; i <= G_DRIP2; i++) {
        seat(i, 2.0f, 7.0f, 0.2f, 11.0f);
        go(i, open < 0.25f ? 1.0f : 0.0f, ampDb, dt);
    }
    if (s_l[G_CREAK].v) {
        CARPHYS *c = racersPlayerPhys(0);
        float v = c ? sqrtf(c->rb.vel[0] * c->rb.vel[0] + c->rb.vel[2] * c->rb.vel[2]) : 0.0f;
        int ground = c && c->noWheelTime < 0.05f;
        s_l[G_CREAK].c.speed = 0.62f + 0.33f * (v > 9.0f ? 1.0f : v / 9.0f);
        go(G_CREAK, ground && v > 0.15f ? 0.35f + 0.65f * (v > 5.0f ? 1.0f : v / 5.0f) : 0.0f, 0.0f, dt * 4.0f);
    }
#ifdef RC_NATIVE_RENDER
    puddlesAndEaves(p, dt);
#endif
    {   /* fresh snow swallows the highs; under a roof the rain outside is dull (its role, sndfx.c) */
        float t = ws && w && w->snow ? 8500.0f : SMX_OPEN;
        s_muffle += (t - s_muffle) * (1.0f - expf(-dt / 1.0f));
        if (t == SMX_OPEN && s_muffle > 0.97f * SMX_OPEN)
            s_muffle = SMX_OPEN;
    }
    if (sndDiag() && (s_logT += dt) >= 1.0f) {
        s_logT = 0.0f;
        logLevel(5, "SNDAMB: open %.2f high %.2f gust %.2f; birds %.2f %.2f wind %.2f (%.0f dB) hum %.2f gull %.2f water %.2f; rain %.2f: hard "
                    "%.2f soft %.2f water %.2f car %.2f roof %.2f; crickets %.2f %.2f drip %.2f %.2f creak %.2f\n", (double)open,
                 (double)high, (double)s_gust, (double)s_l[0].now, (double)s_l[1].now, (double)s_l[2].now, (double)windDb,
                 (double)s_l[3].now, (double)s_l[4].now, (double)s_l[5].now, (double)rain, (double)s_l[6].now, (double)s_l[7].now,
                 (double)s_l[8].now, (double)s_l[9].now, (double)s_l[10].now, (double)s_l[11].now, (double)s_l[12].now,
                 (double)s_l[13].now, (double)s_l[14].now, (double)s_l[15].now);
    }
}
