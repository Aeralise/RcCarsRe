/* The race's weather (not in the PC original; added 2026-12-03 at the user's request: the weather set in Quick race,
 * no NPCs in rain or storm). The Quick race page's Weather row (menuracesum.c, [Weather] Weather=1) picks Default or a
 * weather a mod registered; the choice holds for the races started from it (game mode 1, entry "RaceEntry"). The
 * test aid RCCARSRE_WEATHER=<value> or =<id> sets it without the menu.
 *
 * Since 2026-12-05 (the user: "only the Lua in the exe, the rest in the mod") no weather is built in: a mod's
 * rc.registerWeather (luamod.c) gives each one's parameters (weather.h WEATHERDEF), and this file is the engine of
 * their effects: the rain, the lightning, the fog, the skies, the veil, the grip, the people left out; the night's
 * moon and lamps (night.c) and the snow (snow.c) start from here. The values below in the descriptions of Rain,
 * Storm, Fog and Snow are those of the "weather" mod (docs\modding\examples\weather), which keeps the
 * weathers of 2026-12-03 .. 05 as they were.
 *
 * Rain is the PS2 Smash Cars' rain (SLES_518.00, namespace rain, RAIN::OnTimer / OnCameraChanged / OnRenderScene /
 * CreateExplodeEffect; the Rain record RAIN_PARAMS of every level, the same values everywhere; research\ps2\
 * ps2_format.md "Rain"), per view:
 *  - the strength follows a 60 s wave: w = -sin(3.14 t / 30) (t from 30 s here, so a race starts as the rain
 *    grows), dry while w < -0.75, else (w + 0.75) / 1.75; drops are emitted at 250 x strength per second;
 *  - a drop starts in the camera's frame at x = 2 (2r - 1), z = 1 + 20r, y = 1 + 2 (|xz| - 1) / 22 (1 .. 3 m above),
 *    unless something is above it (the PS2's voxel test; here a ray down from 12 m above it: covered, the drop is
 *    not made but counts); its direction is a 4.5 degree cone around (0.1934, 0.9688, 0.1455), speed -3 m/s, 0.04 m
 *    wide and 0.45 m long, alpha 114.75 / 255. Changed here: the frame is level (the camera's heading only; the PS2
 *    takes the camera's matrix, and with the race camera looking down more than half of the drops start under the
 *    ground, unseen: tested on CARIB, 64 drops alive of 250 against 248 level);
 *  - every frame the drops move along their direction bent by the camera's level velocity (bend 0.25 / 3) and
 *    with 0.8 of the camera's motion (y at most 0); a drop more than 2 m below the eye dies;
 *  - the ground is a ray down 10 m from 5 m in front of the camera, once a second; a drop that reaches it, 1 .. 10 m
 *    from the camera within 25 degrees of its look, at most one per 0.025 s, splashes: 10 particles in a 120 degree
 *    cone upwards at 1.2 +- 0.4 m/s, 0.015 x 0.08 m, alpha 0.5, living 0.14 s (a ring of 90);
 *  - each particle is a quad from its point along its direction, the camera's right as its side, the width growing
 *    with the distance (0.1 .. 2 x 0.7), the alpha fading with it (1 - 0.025 z) to 0 at the tail; colour 180 grey.
 * Changed 2026-12-04 (the user: the rain moved with the car and fell through it; "a bit more realistic"): the drops
 * stay in the world (no share of the camera's motion; new ones are placed ahead by the camera's speed), fall at
 * 7.5 m/s (storm 9.5), up to 700 (storm 1400), 1.6 x that made per second, 0.5 .. 14.5 m ahead (more of them near)
 * and 0.5 .. 4 m above the eye (the race camera is ~0.2 m above the ground); each one's own ground is
 * found by the covered test's ray, and it splashes there; a drop hitting a racer's wheel (its physics sphere) or
 * body box (night.c nightBodyBox) splashes on the car and dies (the user: "splash on the wheels and the body"): a
 * smaller splash thrown with the car's velocity, seen from any distance, with its own rate (one per 0.003 s); as
 * the drawn drops are far fewer than real rain, each car within 20 m also gets splashes of its own on its roof and
 * its wheels' tops (carRain: 50 a second, storm 90, at full strength; none under cover). A drop is drawn as a streak along its motion against the camera's (a 0.035 s blur,
 * 0.25 .. 1.6 m), so it slants when driving through the rain; splashes fall back under gravity.
 * The PS2 also plays its Channel chn_rain.gsf (the sample "dozhd'") while any drop lives: here a loop at the drops'
 * share, the mods' sounds\weather_rain.wav / .ogg / .mp3 / .au (the extension mod has the PS2's), else a made one.
 *
 * Fog (modern, the user's wish 2026-12-03 later): no rain; the fog pale grey and thick (fog.c: the colour 80 % towards
 * (174, 179, 184), the density + 0.065, so 37 % of a surface is left at 15 m and 14 % at 30 m), a faint pale veil, no
 * sun disc / flare; the people and animals stay, the grip and the skies are the dry ones (RCCARSRE_WEATHER=3).
 * Storm (modern): twice the drops at full strength all the time, a darker veil, lightning (a double flash every
 * 5 .. 14 s) and thunder after it (the mods' sounds\weather_thunder.*, else a made rumble).
 * Both: the fog greyer and thicker (fog.c), no sun disc / flare (sunflare.c), a darker veil over the view, the
 * tyres' grip x 0.85 / 0.8 ([Weather] WeatherGrip=1, carphys.c), the people and animals left out at LOAD_INST
 * ([Weather] WeatherNpcs=0, gmload.c), and "<texture>_rain" taken before a texture where a mod has it (tex.c: the PS2
 * levels' rainy skies, research\ps2\build_ps2_rain.py).
 * Snow (2026-12-05, the user's wish; RCCARSRE_WEATHER=5): src\modern\snow.c - the falling snow, the white cover,
 * the frozen water, the grip and the tracks; here a pale overcast sky (the sky pictures turned light grey), a light
 * whitish fog and veil, no sun disc; the people and animals stay. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gmload.h"
#include "mem.h"
#include "rhw.h"
#include "rend.h"
#include "r3d_camera.h"
#include "r3dscene.h"
#include "collide.h"
#include "r3dobj.h"
#include "snd.h"
#include "sndfx.h"
#include "modfs.h"
#include "modconv.h"
#include "modern.h"
#include "gamepad.h"
#include "players.h"
#include "weather.h"
#include "gmnet.h"
#include "night.h"
#include "d3d8emu.h"
#include "ufo.h"
#include "periscope.h"
#include "netsync.h"
#include "csi.h"
#include "tex.h"
#include "racers.h"
#include "race.h"
#include "carphys.h"
#include "snow.h"
#include "luamod.h"
#include "luafx.h"
#ifdef RC_NATIVE_RENDER
#include "nrain.h"
#include "nsnow.h"
#endif

#define W_VIEWS     4
#define W_DROPS     700             /* the rain's pool (the PS2's 250, RAIN +0x40; the extension mod's "drops") */
#define W_DROPS_MAX 1400            /* the most a weather may have */
#define W_SPLASHES  720             /* (the PS2's 90, RAIN +0x4e60) */
#define W_FALL      7.5f            /* m/s (the PS2's 3) */
#define W_FALL_STORM 9.5f
#define W_BLUR      0.035f          /* the streak's length: this much of its motion against the camera */
#define W_SPLASH_N  6               /* particles of a splash (the PS2's 10) */
#define W_CARS      16              /* racers whose bodies stop the rain */
#define W_COVER     12.0f           /* the covered test looks this far above a new drop (the PS2's voxel test is at
                                     * the camera's height; a converted PS2 level's cloud layer at 30 m collides) */

/* the Rain record (RAIN_PARAMS, 0xb8 bytes; the same on every PS2 level) */
#define RP_PERIOD       45.0f       /* +0x10 emittingPeriod */
#define RP_SHOOT_TIME   1.0f        /* +0x14 timeShootRay */
#define RP_SHOOT_LEN    5.0f        /* +0x18 lenShootRay */
#define RP_DISP_X       2.0f        /* +0x1c */
#define RP_NEAR_Z       1.0f        /* +0x20 */
#define RP_DISP_Z       20.0f       /* +0x24 */
#define RP_MIN_Y        1.0f        /* +0x2c */
#define RP_MAX_Y        3.0f        /* +0x30 */
#define RP_SPEED        3.0f        /* +0x34 */
#define RP_SIZE_X       0.04f       /* +0x3c */
#define RP_SIZE_Y       0.45f       /* +0x44 */
#define RP_CAM_DESTROY  2.0f        /* +0x50 CamDifferDestroy */
#define RP_EX_SPEED     1.2f        /* +0x54 */
#define RP_EX_SPEED_D   0.4f        /* +0x58 */
#define RP_EX_ANGLE     120.0f      /* +0x5c */
#define RP_EX_SCALE_X   0.015f      /* +0x60 */
#define RP_EX_SCALE_Y   0.08f       /* +0x68 */
#define RP_EX_TIME      0.14f       /* +0x70 */
#define RP_EX_ALPHA     0.5f        /* +0x74 */
#define RP_GREY         180u        /* +0x04 .. +0x0c R, G, B */
#define W_LAMP_GAIN     3.0f        /* not on the PS2: a lamp's light on a drop, times this */
#define W_LAMP_ALPHA    2.5f        /* and the drop this much more opaque in full lamp light */

typedef struct WPART {              /* a drop or a splash's particle (0x50 bytes on the PS2) */
    float pos[3];                   /* +0x00 */
    float base[3];                  /* +0x10 the direction it was given */
    float dir[3];                   /* +0x20 the direction it is drawn along (bent by the camera's motion) */
    float sizeX, sizeY;             /* +0x30 / +0x34 */
    float alpha;                    /* +0x38 0 .. 255 (the PS2's 128 scale x 2) */
    float time;                     /* +0x3c a splash's age */
    int alive;                      /* +0x40 */
    int splashed;                   /* +0x44 */
    float speed;                    /* +0x48 negative: down along the direction */
    float bend;                     /* +0x4c 0.25 / |speed| (unused since 2026-12-04) */
    float ground;                   /* not on the PS2: the height of the ground under the drop */
} WPART;

typedef struct WVIEW {
    WPART drop[W_DROPS_MAX];
    WPART splash[W_SPLASHES];
    float last[3];                  /* +0x6a90 the eye of the last frame */
    int hasLast;
    float v2[3];                    /* +0x6ab0 the camera's velocity (since 2026-12-04 also y up) */
    float drift[3];                 /* +0x6ac0 v2 x 0.8 x dt */
    float shoot;                    /* +0x6ad0 */
    float groundY;                  /* +0x6ad4 */
    float sinceSplash;              /* +0x6ae0 */
    float sinceCar;                 /* not on the PS2: since the last splash on a car */
    float carAcc[W_CARS];           /* carRain's splashes due per racer */
    float accum;                    /* +0x6aec */
    int ring;                       /* +0x6af8 */
    int alive;                      /* the drops alive (+0x6b04 any) */
} WVIEW;

static int s_choice;                /* the page's choice */
static int s_active;                /* this map's weather */
static int s_hidden;                /* the objects LOAD_INST left out */
static float s_clock;               /* the strength's clock (OnTimer +0x6adc) */
static float s_strength;            /* +0x6ae8 */
static unsigned s_seed = 0x2f6b1d35u;
static WVIEW s_view[W_VIEWS];
static char s_texAlt[0x80];
/* the storm's lightning */
static float s_nextStrike, s_strikeAge = -1.0f, s_thunderIn = -1.0f, s_flash;
static float s_thunderDelay;        /* s between the last flash and its thunder ([Sound] WeatherSound) */
static int s_thunderPick;           /* which thunder the strike plays (the host's choice in a network race) */
/* the sounds */
#define W_THUNDERS WEATHER_THUNDERS  /* the weather's thunders: one of them at random */
static unsigned char *s_rainWave, *s_thunderWave[W_THUNDERS];
static unsigned s_rainSize, s_thunderSize[W_THUNDERS];
static int s_nThunder;
static unsigned s_rainH;
static int s_soundsLoaded;
/* the log's tallies (every 5 s: drops made, covered, alive) */
static int s_made, s_covered, s_carHits, s_carSplash;
static float s_logIn;

static float frand(void)            /* 0 .. 1 (its own generator: the game's rand() stays as it was) */
{
    s_seed = s_seed * 1664525u + 1013904223u;
    return (float)(s_seed >> 8) * (1.0f / 16777216.0f);
}

/* ---- the registry (rc.registerWeather) ---- */

static WEATHERDEF s_def[WEATHER_MAX - 1];
static int s_nDef;
static const WEATHERDEF *s_cur;     /* this map's, NULL: Default */
static char s_rowName[WEATHER_MAX][64];

int weatherRegister(const WEATHERDEF *d)
{
    int i;
    if (!d || !d->id[0])
        return 0;
    for (i = 0; i < s_nDef && _stricmp(s_def[i].id, d->id); i++)
        ;
    if (i == s_nDef) {
        if (s_nDef >= WEATHER_MAX - 1)
            return 0;
        s_nDef++;
    }
    s_def[i] = *d;
    if (s_def[i].rainDrops > W_DROPS_MAX)
        s_def[i].rainDrops = W_DROPS_MAX;
    logMsg("WTHR: the weather \"%s\" (row value %i) registered by the mod %s:%s%s%s%s%s%s%s", d->id, i + 1, d->owner,
           d->rain ? " rain" : "", d->lightning ? " lightning" : "", d->fog ? " fog" : "", d->lamps ? " lamps" : "",
           d->moon ? " moon" : "", d->snow ? " snow" : "", d->freeze ? " ice" : "");
    return 1;
}

void weatherUnregisterOwner(const char *owner, int zip)
{
    int i, n = 0;
    for (i = 0; i < s_nDef; i++) {
        if (s_def[i].ownerZip == zip && !_stricmp(s_def[i].owner, owner))
            continue;
        if (n != i)
            s_def[n] = s_def[i];
        n++;
    }
    s_nDef = n;
    if (s_choice >= weatherCount())
        s_choice = WEATHER_CLEAR;
}

int weatherCount(void)
{
    return 1 + s_nDef;
}

int weatherFind(const char *id)
{
    int i;
    if (!id || !*id)
        return -1;
    if (!_stricmp(id, "default"))
        return WEATHER_CLEAR;
    for (i = 0; i < s_nDef; i++)
        if (!_stricmp(s_def[i].id, id))
            return i + 1;
    return -1;
}

const char *weatherId(int w)
{
    return w == WEATHER_CLEAR ? "default" : w > 0 && w <= s_nDef ? s_def[w - 1].id : NULL;
}

const char *weatherRowName(int w)
{
    /* Default in the game's code pages 1252 / 1250 / 1251 / 1250 */
    static const char *const def[4] = {"Default", "Eredeti", "\xc8\xf1\xf5\xee\xe4\xed\xe0\xff", "Domy\x9c" "lna"};
    int l = luaLangIndex();
    if (l < 0 || l > 3)
        l = 0;
    if (w <= 0 || w > s_nDef)
        return def[l];
    luaTextToGame(s_def[w - 1].name[l][0] ? s_def[w - 1].name[l] : s_def[w - 1].name[0][0] ? s_def[w - 1].name[0] :
                  s_def[w - 1].id, s_rowName[w], sizeof(s_rowName[w]));
    return s_rowName[w];
}

int weatherRowShown(void)
{
    return g_modern.weather && s_nDef > 0;
}

const WEATHERDEF *weatherDef(void)
{
    return s_cur;
}

int weatherChoice(void)
{
    return s_choice;
}

void weatherChoose(int w)
{
    s_choice = w < WEATHER_CLEAR || w >= weatherCount() ? WEATHER_CLEAR : w;
}

int weatherActive(void)
{
    return s_active;
}

/* the level's tables, chairs, sunshades .. have no light map: the original draws them at full light, which suits its sunny sky.
 * Beside the light-mapped ground they glowed in a storm (2026-12-30, the user). As dark as the weather's sky (a mod's sky.dark:
 * the extension mod's Rain 0.72, Storm 0.55); the moonlit night 0.7 */
float weatherPropLight(const R3DOBJ *o)
{
    float k = 1.0f;
    const char *n = o->name;
    if (!s_cur || (!s_cur->overcast && !s_cur->moon))
        return 1.0f;
    for (; *n; n++)             /* (the sky has its own, weather.c's sky pictures) */
        if (!_strnicmp(n, "sky", 3) || !_strnicmp(n, "cloud", 5) || !_strnicmp(n, "nebo", 4))
            return 1.0f;
    if (s_cur && s_cur->moon)
        k = 0.7f;
    else if (s_cur && s_cur->overcast && s_cur->rain && s_cur->skyDark > 0.0f)
        k = s_cur->skyDark;
    return k < 0.3f ? 0.3f : k > 1.0f ? 1.0f : k;
}

int weatherOvercast(void)
{
    return s_cur && s_cur->overcast;
}

int weatherNight(void)
{
    return s_cur && s_cur->lamps && s_cur->moon;
}

int weatherLamps(void)
{
    return s_cur && s_cur->lamps;
}

int weatherHidesClass(const char *clsName, const char *model)
{
    static const char *const npc[] = {"People", "Seagull", "Crab", "Vulture", "Spider", "Dog", "Guard"};
    size_t i;
    if (!s_cur || !s_cur->hideNpcs || g_modern.weatherNpcs || !clsName || !*clsName)
        return 0;                   /* (the road cars drive on) */
    for (i = 0; i < sizeof(npc) / sizeof(npc[0]); i++)
        if (!_stricmp(clsName, npc[i])) {
            size_t k;
            for (k = 0; s_cur->hideNpcs == 2; k++) {
                if (k >= sizeof(s_cur->hideList) / sizeof(s_cur->hideList[0]))
                    return 0;       /* (a list that does not name it) */
                if (s_cur->hideList[k][0] && (!_stricmp(clsName, s_cur->hideList[k]) || (model && !_stricmp(model, s_cur->hideList[k]))))
                    break;
            }
            s_hidden++;
            return 1;
        }
    return 0;
}

const char *weatherTexAlt(const char *name)
{
    size_t n, k;
    if (!s_cur || !s_cur->texSuffix[0] || !name)
        return NULL;
    k = strlen(s_cur->texSuffix);
    if ((n = strlen(name)) + k + 1 > sizeof(s_texAlt))
        return NULL;
    if (n > k && !_stricmp(name + n - k, s_cur->texSuffix))
        return NULL;
    memcpy(s_texAlt, name, n);
    memcpy(s_texAlt + n, s_cur->texSuffix, k + 1);
    return s_texAlt;
}

/* (2026-12-04) a PC track has no rainy sky of its own (the extension mod's "_rain" skies are the PS2 levels' only):
 * in rain and storm a sky / clouds picture (night.c's names: sky*, *_sky*, *_clouds*, and *cloud*) found without
 * "_rain" is turned grey and darker as it is loaded, into a 32-bit copy; NULL: the picture as it is. The map's
 * textures are freed at its end (gmunload.c state 6), so the next race loads them again for its own weather. */
csiPICTURE *weatherSkyPicture(const char *name, const char *path, csiPICTURE *pic)
{
    char low[64];
    csiHEADER hd;
    csiPICTURE *out;
    float keep, dark;
    unsigned m, i, alpha = 0;
    if (!s_cur || !s_cur->skyTint || !name || !pic || !path)
        return NULL;
    for (i = 0; name[i] && i < 63; i++)
        low[i] = (char)(name[i] >= 'A' && name[i] <= 'Z' ? name[i] + 32 : name[i]);
    low[i] = 0;
    if (strncmp(low, "sky", 3) && !strstr(low, "_sky") && !strstr(low, "cloud"))
        return NULL;
    if (s_cur->texSuffix[0]) {      /* (a "<suffix>" file found by texFindFile: already the weather's) */
        size_t k = strlen(s_cur->texSuffix);
        for (i = 0; path[i]; i++)
            if (!_strnicmp(path + i, s_cur->texSuffix, k) && path[i + k] == '.')
                return NULL;
    }
    memset(&hd, 0, sizeof(hd));
    hd.width = pic->h.width;
    hd.height = pic->h.height;
    hd.mips = pic->h.mips;
    csiHeaderApplyFormat(&hd, CSI_ARGB8888);
    for (i = 0; i < pic->h.channels && i < 8; i++)
        if (pic->h.names[i] == 'A')
            alpha = 1;
    if (!(out = csiCreateImage(&hd)))
        return NULL;
    if (!alpha)
        out->h.reserved04 = CSI_MOD_OPAQUE;     /* (opaque as the original: tex.c leaves TEXS_ALPHA off) */
    keep = s_cur->skyKeep;          /* (the colour left; the rest the grey of its light) */
    dark = s_cur->skyDark;
    for (m = 0; m < pic->h.mips; m++) {
        unsigned w = pic->h.width >> m, h = pic->h.height >> m, n;
        unsigned char *p;
        if (!w)
            w = 1;
        if (!h)
            h = 1;
        if (!out->mip[m] || !csiToBGRA(pic, (int)m, out->mip[m], (int)w * 4)) {
            csiDestroyImage(out);
            return NULL;
        }
        for (p = out->mip[m], n = w * h; n--; p += 4) {
            float l = 0.114f * p[0] + 0.587f * p[1] + 0.299f * p[2], c[3];
            int k;
            for (k = 0; k < 3; k++) {
                c[k] = (l + (p[k] - l) * keep) * dark;
                c[k] += k == 0 ? 6.0f : k == 1 ? 3.0f : 0.0f;  /* (a little blue in the grey) */
                p[k] = (unsigned char)(c[k] > 255.0f ? 255 : c[k] < 0.0f ? 0 : (int)(c[k] + 0.5f));
            }
        }
    }
    logLevel(2, "WTHR: %s: the sky made grey%s%s%s%s\n", name, s_cur->texSuffix[0] ? " (no " : "",
             s_cur->texSuffix[0] ? name : "", s_cur->texSuffix, s_cur->texSuffix[0] ? ")" : "");
    return out;
}

float weatherDust(void)
{
    return s_cur && s_cur->rain && !s_cur->snow ? s_cur->rainDust : 1.0f;
}

float weatherGrip(void)
{
    if (!s_cur || !g_modern.weatherGrip || !(s_cur->grip > 0.0f))
        return 1.0f;
    return s_cur->grip;
}

void weatherFog(unsigned *color, float *density)
{
    unsigned c, g, out = 0;
    float k;
    int s;
    if (!s_cur || !s_cur->fog || !color || !density)
        return;
    g = s_cur->fogColor;
    k = s_cur->fogBlend;
    c = *color;
    for (s = 0; s <= 16; s += 8) {
        float x = (float)(c >> s & 0xff), y = (float)(g >> s & 0xff);
        out |= ((unsigned)(x + (y - x) * k) & 0xff) << s;
    }
    *color = (c & 0xff000000u) | out;
    *density += s_cur->fogDensity;
}

/* ---- the sounds ---- */

static void putLe(unsigned char *p, unsigned v, int n)
{
    int i;
    for (i = 0; i < n; i++)
        p[i] = (unsigned char)(v >> (8 * i));
}

/* a RIFF WAVE of 16-bit mono samples (memAlloc'ed) */
static unsigned char *waveMake(const short *pcm, unsigned frames, unsigned rate, unsigned *size)
{
    unsigned data = frames * 2;
    unsigned char *w = (unsigned char *)memAlloc(44 + data);
    if (!w)
        return NULL;
    memcpy(w, "RIFF", 4);
    putLe(w + 4, 36 + data, 4);
    memcpy(w + 8, "WAVEfmt ", 8);
    putLe(w + 16, 16, 4);
    putLe(w + 20, 1, 2);
    putLe(w + 22, 1, 2);
    putLe(w + 24, rate, 4);
    putLe(w + 28, rate * 2, 4);
    putLe(w + 32, 2, 2);
    putLe(w + 34, 16, 2);
    memcpy(w + 36, "data", 4);
    putLe(w + 40, data, 4);
    memcpy(w + 44, pcm, data);
    *size = 44 + data;
    return w;
}

static short clip16(float v)
{
    return (short)(v > 32767.0f ? 32767 : v < -32768.0f ? -32768 : (int)v);
}

/* a made rain loop (no mod gives one): band-passed noise with drop ticks, 4 s, its end crossfaded into its start */
static unsigned char *rainSynth(unsigned *size)
{
    enum { RATE = 22050, LEN = RATE * 4, FADE = RATE / 2 };
    float *f = (float *)memAlloc(sizeof(float) * (LEN + FADE));
    short *pcm = (short *)memAlloc(sizeof(short) * LEN);
    unsigned char *w = NULL;
    float lo = 0.0f, hi = 0.0f, tick = 0.0f, tickF = 0.0f, ph = 0.0f;
    int i;
    if (f && pcm) {
        for (i = 0; i < LEN + FADE; i++) {
            float n = frand() * 2.0f - 1.0f, v;
            lo += (n - lo) * 0.55f;         /* about 3 kHz low pass */
            hi += (lo - hi) * 0.08f;        /* minus about 300 Hz: a band of hiss */
            v = (lo - hi) * 0.55f;
            if (frand() < 0.0016f) {        /* a drop on something near: a short falling tick */
                tick = 0.25f + frand() * 0.35f;
                tickF = 0.18f + frand() * 0.25f;
            }
            ph += tickF;
            v += tick * sinf(ph);
            tick *= 0.992f;
            f[i] = v;
        }
        for (i = 0; i < LEN; i++) {
            float v = f[i];
            if (i < FADE) {                 /* the start takes the tail: the loop has no seam */
                float t = (float)i / (float)FADE;
                v = f[i] * t + f[LEN + i] * (1.0f - t);
            }
            pcm[i] = clip16(v * 9000.0f);
        }
        w = waveMake(pcm, LEN, RATE, size);
    }
    memFree(f);
    memFree(pcm);
    return w;
}

/* a made thunder: a crack, then a brown-noise rumble swelling and dying away, 4.5 s */
/* the made thunder (no mod sound): until 2026-12-04 97 % of it under 200 Hz, which small speakers hardly play
 * (the user did not hear it); now a crack (high noise, 0.3 s), secondary cracks in the first second, a mid band
 * (~100 .. 900 Hz) rolling body and the low rumble, normalised to 0.9 of full scale; 4.5 s */
static unsigned char *thunderSynth(unsigned *size)
{
    enum { RATE = 22050, LEN = RATE * 9 / 2 };
    float *f = (float *)memAlloc(sizeof(float) * LEN);
    short *pcm = (short *)memAlloc(sizeof(short) * LEN);
    unsigned char *w = NULL;
    float brown = 0.0f, lp = 0.0f, lp2 = 0.0f, bl = 0.0f, bh = 0.0f, hp = 0.0f, swell = 0.0f, target = 1.0f, peak = 0.0f,
          cracks[4];
    int i, k;
    for (k = 0; k < 4; k++)
        cracks[k] = 0.08f + frand() * 0.9f;
    if (f && pcm) {
        for (i = 0; i < LEN; i++) {
            float t = (float)i / RATE, n = frand() * 2.0f - 1.0f, env, crack = 0.0f, v, band;
            brown = brown * 0.995f + n * 0.12f;
            lp += (brown - lp) * 0.06f;
            lp2 += (lp - lp2) * 0.12f;
            bh += (n - bh) * 0.23f;             /* (~900 Hz low pass of the white noise) */
            bl += (bh - bl) * 0.03f;            /* (~100 Hz) */
            band = bh - bl;
            hp = n - bh;                        /* (the highs, for the cracks) */
            if (!(i % 2205))                    /* the rumble's rolls */
                target = 0.45f + frand() * 0.75f;
            swell += (target - swell) * 0.0006f;
            env = (t < 0.05f ? t / 0.05f : 1.0f) * expf(-t * 0.75f) * swell;
            if (t < 0.3f)
                crack += expf(-t * 14.0f);
            for (k = 0; k < 4; k++)
                if (t >= cracks[k] && t < cracks[k] + 0.25f)
                    crack += 0.55f * expf(-(t - cracks[k]) * 18.0f);
            v = lp2 * 1.2f * env + band * 5.0f * env + (hp * 0.8f + band * 1.2f) * crack;
            f[i] = v;
            if (fabsf(v) > peak)
                peak = fabsf(v);
        }
        for (i = 0; i < LEN; i++)
            pcm[i] = clip16(f[i] / (peak > 1e-6f ? peak : 1.0f) * 0.9f * 32767.0f);
        w = waveMake(pcm, LEN, RATE, size);
    }
    memFree(f);
    memFree(pcm);
    return w;
}

/* a mod's sounds\<name>.wav / .ogg / .mp3 / .au (the highest priority first) as a WAVE */
static unsigned char *modSound(const char *name, unsigned *size)
{
    static const char *const ext[4] = {"wav", "ogg", "mp3", "au"};
    int i, k;
    for (i = modsOwnCount() - 1; i >= 0; i--)
        for (k = 0; k < 4; k++) {
            char rel[64], err[160];
            unsigned n = 0, out = 0;
            int conv = 0;
            unsigned char *d, *w;
            _snprintf(rel, sizeof(rel), "sounds\\%s.%s", name, ext[k]);
            rel[sizeof(rel) - 1] = 0;
            if (!(d = (unsigned char *)modsOwnRead(i, rel, &n)))
                continue;
            w = (unsigned char *)sndMakeWave(d, n, ext[k], &out, &conv, err, sizeof(err));
            memFree(d);
            if (w) {
                char mod[64];
                mod[0] = 0;
                modsOwnInfo(i, mod, sizeof(mod), NULL, NULL, 0);
                logLevel(5, "WTHR: %s from the mod %s's %s\n", name, mod, rel);
                *size = out;
                return w;
            }
            logWarn("WTHR: %s can't be decoded (%s)", rel, err);
        }
    return NULL;
}

unsigned char *weatherModSound(const char *name, unsigned *size)
{
    return modSound(name, size);
}

static void soundsFree(void);

/* the weather's sounds (its own names; the mods' files, else made ones); again for every map (a weather's names) */
static void soundsLoad(const WEATHERDEF *d)
{
    soundsFree();
    s_soundsLoaded = 1;
    if (d->rain && !(s_rainWave = d->rainSound[0] ? modSound(d->rainSound, &s_rainSize) : NULL))
        s_rainWave = rainSynth(&s_rainSize);
    if (d->lightning) {             /* (the mods' thunders, the user's two of 2026-12-04 in the extension mod; else
                                     * the made one) */
        int i;
        s_nThunder = 0;
        for (i = 0; i < d->nThunder && i < W_THUNDERS; i++) {
            unsigned char *w;
            if (d->thunder[i][0] && (w = modSound(d->thunder[i], &s_thunderSize[s_nThunder])) != NULL)
                s_thunderWave[s_nThunder++] = w;
        }
        if (!s_nThunder && (s_thunderWave[0] = thunderSynth(&s_thunderSize[0])) != NULL)
            s_nThunder = 1;
    }
}

static void soundsStop(void)
{
    if (s_rainH)
        sndWaveStop(s_rainH);
    s_rainH = 0;
}

static void soundsFree(void)
{
    soundsStop();
    memFree(s_rainWave);
    {
        int i;
        for (i = 0; i < W_THUNDERS; i++) {
            memFree(s_thunderWave[i]);
            s_thunderWave[i] = NULL;
            s_thunderSize[i] = 0;
        }
        s_nThunder = 0;
    }
    s_rainWave = NULL;
    s_rainSize = 0;
    s_soundsLoaded = 0;
}

/* the loop's volume by the drops alive (silent while the game stands) */
static void rainSound(int alive, int cap)
{
    float share = cap > 0 ? (float)alive / (float)cap : 0.0f, dB;
    if (!s_rainWave)
        return;
    if (g_gmp.idle || share <= 0.0f) {
        soundsStop();
        return;
    }
    if (share > 1.0f)
        share = 1.0f;
    dB = 20.0f * log10f(share < 0.05f ? 0.05f : share) + (s_cur ? s_cur->rainVolume : -5.0f);
    if (!s_rainH || !sndWavePlaying(s_rainH)) {
        sndWaveStop(s_rainH);       /* (one that stands for a moment: else it would play on with no handle, in the menus too) */
        s_rainH = sndPlayWaveH(s_rainWave, s_rainSize, dB, 1);
        sndWaveRole(s_rainH, SFXR_RAIN, 1.0f);      /* ([Sound]: duller under a roof) */
        return;
    }
    sndWaveVolume(s_rainH, dB);
}

/* ---- the map ---- */

static void mapStart(const GMMAP *map)
{
    const char *env = getenv("RCCARSRE_WEATHER");
    const WEATHERDEF *d;
    int w = s_choice, i;
    s_active = WEATHER_CLEAR;
    s_cur = NULL;
    s_hidden = 0;
    if (env && *env) {              /* (a test aid: a value or an id; "storm,0": the first race's, then the next ones') */
        static int nth;
        char one[32];
        int e, n = nth;
        if (map && !_stricmp(map->entry, "RaceEntry"))
            nth++;
        while (n-- > 0 && strchr(env, ','))
            env = strchr(env, ',') + 1;
        for (n = 0; env[n] && env[n] != ',' && n < 31; n++)
            one[n] = env[n];
        one[n] = 0;
        env = one;
        e = *env >= '0' && *env <= '9' ? atoi(env) : weatherFind(env);
        if (e >= 0 && e < weatherCount())
            w = e;
        else
            logWarn("WTHR: RCCARSRE_WEATHER=%s: no such weather (%i registered)", env, s_nDef);
    }
    if (map && (gsGetMode() == 7 || gsGetMode() == 8) && !_stricmp(map->entry, "NetEntry"))
        w = gmRaceNetGetWeather();  /* (a network race: the host's weather from the session, gmnet.c 'WTHR') */
    else if (gsGetMode() != 1 || !map || _stricmp(map->entry, "RaceEntry"))
        w = WEATHER_CLEAR;
    if (!g_modern.weather || w < 0 || w >= weatherCount())
        w = WEATHER_CLEAR;
    s_active = w;
    if (!s_active)
        return;
    s_cur = d = &s_def[w - 1];
    logMsg("WTHR: %s on %s (%s), the mod %s's", d->id, map->name, map->entry, d->owner);
    if (d->lamps)                   /* (the night's moon and lamps, or a storm's lamps without the moon: night.c) */
        nightStart(d->moon, d->light);
    if (d->snow || d->freeze)       /* (the snow and the ice: snow.c) */
        snowStart(d);
    for (i = 0; i < W_VIEWS; i++)
        memset(&s_view[i], 0, sizeof(s_view[i]));
    s_clock = 30.0f;                /* (the wave's rising half: a race starts as the rain grows) */
    s_strength = 0.0f;
    s_nextStrike = 4.0f + frand() * 6.0f;
    s_strikeAge = -1.0f;
    s_thunderIn = -1.0f;
    s_flash = 0.0f;
    if (d->rain || d->lightning)
        soundsLoad(d);
}

static void mapEnd(void)
{
    if (s_active) {
        TEXTURE *t;
        int i;
        logMsg("WTHR: the map's end; LOAD_INST left %i people and animals out", s_hidden);
        for (i = 0; (t = texGetByIndex(i)) != NULL; i++)    /* (a test aid: does a sky outlive the map?) */
            if (t->name[0] && (!_strnicmp(t->name, "sky", 3) || strstr(t->name, "_sky") || strstr(t->name, "cloud")))
                logLevel(6, "WTHR: sky texture %s: flags 0x%x state 0x%x%s\n", t->name, t->flags, t->state,
                         (t->flags & TEXF_MAP) && !(t->flags & (TEXF_DB | TEXF_MANUAL)) ? " (freed with the map)" :
                         " (KEPT past the map)");
    }
    nightEnd();                    /* (the night's, or the storm's lamps; nothing when off) */
    snowEnd();
    s_active = WEATHER_CLEAR;
    s_cur = NULL;
    soundsStop();
}

/* a client (the added sync, netsync.c): the host's strike {float thunder in, int which thunder} */
void weatherNetStrike(const unsigned char *data, int len)
{
    if (len < 8 || !s_cur || !s_cur->lightning)
        return;
    memcpy(&s_thunderIn, data, 4);
    memcpy(&s_thunderPick, data + 4, 4);
    if (!(s_thunderIn >= 0.0f && s_thunderIn < 10.0f))
        s_thunderIn = 1.0f;
    s_thunderDelay = s_thunderIn;
    s_strikeAge = 0.0f;
    logLevel(6, "WTHR: the host's lightning (thunder in %.1f s)\n", (double)s_thunderIn);
}

/* RAIN::OnTimer: the strength; the storm's lightning */
static void frame(void)
{
    float dt = g_gmp.dt, w;
    if (s_cur && (s_cur->snow || s_cur->freeze))
        snowFrame(g_gmp.idle ? 0.0f : dt);
    if (s_cur && !gmRaceScreen()) { /* (the race is left, its map stays until the next one: no rain in the menus) */
        soundsStop();
        padWeather(0.0f, 0.0f);
        return;
    }
    if (!s_cur || !(s_cur->rain || s_cur->lightning) || g_gmp.idle || !(dt > 0.0f))
        return;
    if (dt > 0.1f)
        dt = 0.1f;
    w = -sinf(3.14f * s_clock / (RP_PERIOD / 1.5f));
    s_clock += dt;
    s_strength = w < -0.75f ? 0.0f : (w + 0.75f) / 1.75f;
    if (s_cur->rainFull)
        s_strength = 1.0f;
    padWeather(s_cur->rain ? s_strength : 0.0f, s_cur->lightning ? 1.0f : 0.0f);    /* (the pads' haptics, gamepad.c) */
    if (s_cur->lightning) {
        if (netSyncClient())                    /* (the added sync: the host's strikes, weatherNetStrike) */
            s_nextStrike = 5.0f;
        if ((s_nextStrike -= dt) <= 0.0f) {     /* a strike: the flash now, the thunder after 0.3 .. 2 s */
            s_strikeAge = 0.0f;
            s_thunderIn = 0.3f + frand() * 1.7f;
            s_thunderDelay = s_thunderIn;
            s_nextStrike = s_cur->strikeMin + frand() * (s_cur->strikeMax - s_cur->strikeMin);
            s_thunderPick = (int)(frand() * 1000.0f);
            if (netSyncHost()) {
                unsigned char b[8];
                memcpy(b, &s_thunderIn, 4);
                memcpy(b + 4, &s_thunderPick, 4);
                netSyncEvent(NS_CLS_LGHT, 0, b, 8);
            }
            logLevel(6, "WTHR: lightning (thunder in %.1f s, the next in %.1f s)\n", (double)s_thunderIn,
                     (double)s_nextStrike);
        }
        s_flash = 0.0f;
        if (s_strikeAge >= 0.0f) {              /* a double flash: 0.07 s, a 0.1 s gap, then a 0.35 s fade */
            float a = s_strikeAge;
            if (a < 0.07f)
                s_flash = 0.75f;
            else if (a >= 0.17f && a < 0.52f)
                s_flash = 1.0f - (a - 0.17f) / 0.35f;
            s_strikeAge += dt;
            if (s_strikeAge > 0.6f)
                s_strikeAge = -1.0f;
        }
        if (s_thunderIn >= 0.0f && (s_thunderIn -= dt) < 0.0f && s_nThunder) {
            padThunder();                       /* (the pads' haptics: a far rumble) */
            int t = (s_thunderPick < 0 ? 0 : s_thunderPick) % s_nThunder;
            unsigned h = sndPlayWaveH(s_thunderWave[t], s_thunderSize[t], -1.0f - frand() * 4.0f, 0);
            logLevel(5, "WTHR: thunder %i of %i (%s)\n", t + 1, s_nThunder, h ? "playing" : "no channel");
            /* ([Sound] WeatherSound: 0.3 .. 2 s after the flash are 100 .. 690 m) */
            sndWaveRole(h, SFXR_THUNDER, 1.0f - (s_thunderDelay - 0.3f) / 1.7f);
        }
    }
}

/* ---- a view's rain (RAIN::OnCameraChanged / OnRenderScene) ---- */

static void norm3(float *v)
{
    float l = sqrtf(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
    if (l > 1e-6f)
        v[0] /= l, v[1] /= l, v[2] /= l;
}

/* a random direction within a cone of half angle deg around the unit axis a */
static void cone(const float *a, float deg, float *out)
{
    float c = cosf(deg * (3.14159265f / 180.0f)), z = 1.0f - frand() * (1.0f - c), r = sqrtf(1.0f - z * z),
          p = frand() * 6.2831853f, u[3], v[3], t[3] = {0.0f, 0.0f, 1.0f};
    if (fabsf(a[2]) > 0.9f)
        t[0] = 1.0f, t[2] = 0.0f;
    u[0] = a[1] * t[2] - a[2] * t[1];
    u[1] = a[2] * t[0] - a[0] * t[2];
    u[2] = a[0] * t[1] - a[1] * t[0];
    norm3(u);
    v[0] = a[1] * u[2] - a[2] * u[1];
    v[1] = a[2] * u[0] - a[0] * u[2];
    v[2] = a[0] * u[1] - a[1] * u[0];
    out[0] = a[0] * z + (u[0] * cosf(p) + v[0] * sinf(p)) * r;
    out[1] = a[1] * z + (u[1] * cosf(p) + v[1] * sinf(p)) * r;
    out[2] = a[2] * z + (u[2] * cosf(p) + v[2] * sinf(p)) * r;
}

static int rayDown(const float *from, float len, float *hitY)
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};
    COLLHIT hit;
    if (!g_scene)
        return 0;
    memset(&hit, 0, sizeof(hit));
    if (!collRay(g_scene, from, down, len, 0, &hit))
        return 0;
    if (hitY)
        *hitY = hit.point[1];
    return 1;
}

/* RAIN::CreateExplodeEffect: a splash's particle */
static void splashMake(WVIEW *v, const float *at, const float *vel, float scale, float size)
{
    static const float up[3] = {0.0f, 1.0f, 0.0f};
    WPART *p = &v->splash[v->ring];
    float sp;
    int k;
    memset(p, 0, sizeof(*p));
    p->pos[0] = at[0], p->pos[1] = at[1] + 0.01f, p->pos[2] = at[2];
    cone(up, RP_EX_ANGLE * 0.5f, p->base);
    sp = RP_EX_SPEED + (frand() * 2.0f - 1.0f) * RP_EX_SPEED_D;
    for (k = 0; k < 3; k++)
        p->base[k] = p->base[k] * sp * scale + (vel ? vel[k] : 0.0f);   /* (the velocity: gravity bends it) */
    p->dir[0] = p->base[0], p->dir[1] = p->base[1], p->dir[2] = p->base[2];
    norm3(p->dir);
    p->speed = 1.0f;
    p->sizeX = RP_EX_SCALE_X * size;
    p->sizeY = RP_EX_SCALE_Y * size;
    p->alpha = 255.0f * RP_EX_ALPHA;
    p->alive = 1;
    v->ring = (v->ring + 1) % W_SPLASHES;
}

/* the racers' body boxes (night.c nightBodyBox), refreshed when a racer's instance changes */
static struct { const R3DINST *inst; float box[6]; } s_carBox[W_CARS];

/* 1 when pos is inside a racer's wheel (its physics sphere) or body box; at: where it splashes, vel: the car's
 * velocity there */
static int carHit(const float *pos, float *at, float *vel)
{
    int i, j, k;
    for (i = 0; i < W_CARS; i++) {
        const float *m, *cv;
        struct COLLOBJ *obj;
        struct CARPHYS *ph;
        const R3DINST *inst;
        float d[3], l[3], dd, *b;
        if (!racerCar(i, &m, NULL, &cv, &obj))
            break;
        if (!(inst = racerInst(obj)) || (inst->flags & 3))
            continue;
        d[0] = pos[0] - m[12], d[1] = pos[1] - m[13], d[2] = pos[2] - m[14];
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 16.0f)
            continue;
        for (k = 0; k < 3; k++)
            vel[k] = cv ? cv[k] : 0.0f;
        if ((ph = racerPhys(obj)) != NULL)
            for (j = 0; j < ph->nWheels && j < 6; j++) {    /* the wheels */
                float c[3], r = ph->w[j].radius, e[3];
                if (!(r > 0.0f))
                    continue;
                carPhysWheelCentre(ph, j, 0, c);
                e[0] = pos[0] - c[0], e[1] = pos[1] - c[1], e[2] = pos[2] - c[2];
                if (e[0] * e[0] + e[1] * e[1] + e[2] * e[2] < r * r) {
                    at[0] = pos[0], at[1] = pos[1], at[2] = pos[2];
                    return 1;
                }
            }
        if (s_carBox[i].inst != inst) {
            if (!nightBodyBox(inst, s_carBox[i].box))
                continue;
            s_carBox[i].inst = inst;
        }
        b = s_carBox[i].box;
        for (k = 0; k < 3; k++) {
            const float *ax = m + 4 * k;
            float l2 = ax[0] * ax[0] + ax[1] * ax[1] + ax[2] * ax[2];
            if (!(l2 > 1e-12f))
                break;
            l[k] = (d[0] * ax[0] + d[1] * ax[1] + d[2] * ax[2]) / l2;
        }
        if (k < 3)
            continue;
        if (l[0] < b[0] || l[0] > b[3] || l[1] < b[1] || l[1] > b[4] || l[2] < b[2] || l[2] > b[5])
            continue;
        dd = (b[4] - l[1]) * sqrtf(m[4] * m[4] + m[5] * m[5] + m[6] * m[6]);
        at[0] = pos[0], at[2] = pos[2];
        at[1] = pos[1] + (dd < 0.15f ? dd : 0.0f);         /* (near the roof: on it, else where it hit) */
        return 1;
    }
    return 0;
}

/* a new drop in the camera's level frame (eye, right, up, forward; the PS2 takes the camera's own matrix, so with
 * the race camera looking down its far drops start under the ground and are never seen: here the frame keeps the
 * camera's heading only, the heights are above the eye). Since 2026-12-04 the volume is wider and higher and moved
 * ahead by the camera's level velocity (vc) for the time the drop falls, so the rain meets the moving camera; one
 * ray down from W_COVER above it is both the covered test and the drop's own ground */
static int dropMake(WPART *p, const float *eye, const float *rt, const float *up, const float *fw, const float *vc,
                    float fall)
{
    static const float axis[3] = {0.1934f, 0.9688f, 0.1455f};
    float r = frand(), z = 0.5f + 14.0f * r * sqrtf(r), x = (2.0f * frand() - 1.0f) * (1.0f + 0.55f * z),
          y = 0.5f + 3.5f * frand(), q[3], top[3], a[3], hy, t;
    int k, hit;
    for (k = 0; k < 3; k++)
        q[k] = eye[k] + rt[k] * x + up[k] * y + fw[k] * z;
    t = (y + 0.3f) / fall;              /* (about when it reaches the ground under the eye) */
    q[0] += vc[0] * t, q[2] += vc[2] * t;
    top[0] = q[0], top[1] = q[1] + W_COVER, top[2] = q[2];
    hit = rayDown(top, W_COVER + 40.0f, &hy);
    if (hit && hy > q[1]) {  /* something above it: no rain here */
        s_covered++;
        return 0;
    }
    s_made++;
    memset(p, 0, sizeof(*p));
    p->pos[0] = q[0], p->pos[1] = q[1], p->pos[2] = q[2];
    p->ground = hit ? hy : q[1] - 60.0f;
    a[0] = axis[0], a[1] = axis[1], a[2] = axis[2];
    norm3(a);
    cone(a, 4.5f, p->base);
    p->dir[0] = p->base[0], p->dir[1] = p->base[1], p->dir[2] = p->base[2];
    p->speed = -fall;
    p->sizeX = RP_SIZE_X;
    p->sizeY = RP_SIZE_Y;
    p->alpha = 150.0f;
    p->alive = 1;
    return 1;
}

/* the drawn streak: along the drop's motion against the camera's (vel: the drop's world velocity) */
static void streak(WPART *p, const float *vel, const float *vc)
{
    float r[3] = {vc[0] - vel[0], vc[1] - vel[1], vc[2] - vel[2]}, l = sqrtf(r[0] * r[0] + r[1] * r[1] + r[2] * r[2]);
    if (l < 1e-3f)
        return;
    p->dir[0] = r[0] / l, p->dir[1] = r[1] / l, p->dir[2] = r[2] / l;
    l *= W_BLUR;
    p->sizeY = l < 0.25f ? 0.25f : l > 1.6f ? 1.6f : l;
}

/* a splash where the camera sees it well (1 .. 20 m, within 35 degrees of its look), at most one per 0.01 s */
static void splashAt(WVIEW *v, const float *eye, const float *fw, const float *at)
{
    float dx = at[0] - eye[0], dz = at[2] - eye[2], d2 = dx * dx + dz * dz, fl2 = sqrtf(fw[0] * fw[0] + fw[2] * fw[2]);
    int k;
    if (v->sinceSplash < 0.01f || d2 < 1.0f || d2 > 400.0f || fl2 < 1e-4f ||
        (dx * fw[0] + dz * fw[2]) / (sqrtf(d2) * fl2) < cosf(35.0f * (3.14159265f / 180.0f)))
        return;
    for (k = 0; k < W_SPLASH_N; k++)
        splashMake(v, at, NULL, 1.0f, 1.0f);
    v->sinceSplash = 0.0f;
}

/* a splash on a car (any distance in front of the eye; its own rate, one per 0.003 s), thrown with the car */
static void splashCar(WVIEW *v, const float *eye, const float *fw, const float *at, const float *vel)
{
    float d[3] = {at[0] - eye[0], at[1] - eye[1], at[2] - eye[2]};
    int k;
    if (v->sinceCar < 0.003f || d[0] * fw[0] + d[1] * fw[1] + d[2] * fw[2] < 0.05f ||
        d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 400.0f)
        return;
    for (k = 0; k < 4; k++)
        splashMake(v, at, vel, 0.6f, 1.6f);
    v->sinceCar = 0.0f;
    s_carSplash++;
}

/* the rain on the cars (the user: "splash on the wheels and the body"): the drawn drops are far fewer than real ones,
 * so a car near the eye gets splashes of its own at random points of its roof (70 %) and its wheels' tops, 50 a
 * second (storm 90) at full strength, unless something covers it (one ray down from 12 m over it a frame) */
static void carRain(WVIEW *v, const float *eye, const float *fw, float dt)
{
    float rate = s_cur->rainCarSplashes * s_strength;
    int i, k;
    for (i = 0; i < W_CARS; i++) {
        const float *m, *cv;
        struct COLLOBJ *obj;
        struct CARPHYS *ph;
        const R3DINST *inst;
        float d[3], top[3], hy, at[3], vel[3], *b;
        if (!racerCar(i, &m, NULL, &cv, &obj))
            break;
        if (!(inst = racerInst(obj)) || (inst->flags & 3))
            continue;
        d[0] = m[12] - eye[0], d[1] = m[13] - eye[1], d[2] = m[14] - eye[2];
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 400.0f || d[0] * fw[0] + d[1] * fw[1] + d[2] * fw[2] < -1.0f)
            continue;
        if ((v->carAcc[i] += rate * dt) < 1.0f)
            continue;
        top[0] = m[12], top[1] = m[13] + W_COVER, top[2] = m[14];
        if (rayDown(top, W_COVER - 0.5f, &hy) && hy > m[13] + 0.3f) {   /* covered */
            v->carAcc[i] = 0.0f;
            continue;
        }
        if (s_carBox[i].inst != inst) {
            if (!nightBodyBox(inst, s_carBox[i].box))
                continue;
            s_carBox[i].inst = inst;
        }
        b = s_carBox[i].box;
        ph = racerPhys(obj);
        for (k = 0; k < 3; k++)
            vel[k] = cv ? cv[k] : 0.0f;
        while (v->carAcc[i] >= 1.0f) {
            int j;
            v->carAcc[i] -= 1.0f;
            if (ph && ph->nWheels > 0 && frand() < 0.3f) {     /* a wheel's top */
                j = (int)(frand() * (float)(ph->nWheels < 6 ? ph->nWheels : 6)) % 6;
                if (!(ph->w[j].radius > 0.0f))
                    continue;
                carPhysWheelCentre(ph, j, 0, at);
                at[1] += ph->w[j].radius * 0.95f;
            } else {                    /* the roof: the body box's top face */
                float l[3] = {b[0] + (b[3] - b[0]) * frand(), b[4], b[2] + (b[5] - b[2]) * frand()};
                for (k = 0; k < 3; k++)
                    at[k] = m[12 + k] + m[k] * l[0] + m[4 + k] * l[1] + m[8 + k] * l[2];
            }
            for (k = 0; k < 3; k++)
                splashMake(v, at, vel, 0.6f, 1.6f);
            s_carSplash++;
        }
    }
}

static void viewMove(WVIEW *v, R3D_CAMERA *cam, float dt)
{
    float eye[3], up[3], rt[3], fw[3], lup[3], lrt[3], lfw[3],
          fall = s_cur->rainFall > 0.5f ? s_cur->rainFall : W_FALL;
    int cap = s_cur->rainDrops > 0 ? s_cur->rainDrops : W_DROPS, toEmit, made = 0, i, k;
    camGetBasis(cam, eye, up, rt, fw);
    if (v->hasLast) {
        float d[3] = {eye[0] - v->last[0], eye[1] - v->last[1], eye[2] - v->last[2]};
        if (d[0] * d[0] + d[1] * d[1] + d[2] * d[2] > 25.0f * 25.0f) {  /* a cut: the rain begins anew */
            memset(v->drop, 0, sizeof(v->drop));
            memset(v->splash, 0, sizeof(v->splash));
            v->hasLast = 0;
        } else {
            for (k = 0; k < 3; k++) {   /* (smoothed: the camera's jitter would shake the streaks) */
                float s = d[k] / dt;
                if (s > 60.0f)
                    s = 60.0f;
                if (s < -60.0f)
                    s = -60.0f;
                v->v2[k] += (s - v->v2[k]) * (dt * 8.0f > 1.0f ? 1.0f : dt * 8.0f);
            }
        }
    }
    if (!v->hasLast)
        v->v2[0] = v->v2[1] = v->v2[2] = 0.0f;
    v->last[0] = eye[0], v->last[1] = eye[1], v->last[2] = eye[2];
    v->hasLast = 1;
    v->groundY = eye[1];            /* (the log's: no longer one ground for all) */
    v->sinceSplash += dt;
    v->sinceCar += dt;
    v->accum += dt * (float)cap * 1.6f * s_strength;
    toEmit = (int)v->accum;
    v->accum -= (float)toEmit;
    v->alive = 0;
    lup[0] = 0.0f, lup[1] = 1.0f, lup[2] = 0.0f;   /* (the level frame: the camera's heading) */
    lfw[0] = fw[0], lfw[1] = 0.0f, lfw[2] = fw[2];
    lrt[0] = rt[0], lrt[1] = 0.0f, lrt[2] = rt[2];
    if (lfw[0] * lfw[0] + lfw[2] * lfw[2] < 1e-6f || lrt[0] * lrt[0] + lrt[2] * lrt[2] < 1e-6f) {
        lup[0] = up[0], lup[1] = up[1], lup[2] = up[2];
        lfw[0] = fw[0], lfw[1] = fw[1], lfw[2] = fw[2];
        lrt[0] = rt[0], lrt[1] = rt[1], lrt[2] = rt[2];
    }
    norm3(lfw);
    norm3(lrt);
    for (i = 0; i < cap; i++) {
        WPART *p = &v->drop[i];
        float vel[3], dx, dz, at[3], cv[3];
        if (!p->alive) {
            if (made < toEmit) {
                made++;
                if (!dropMake(p, eye, lrt, lup, lfw, v->v2, fall))
                    continue;
            } else
                continue;
        }
        for (k = 0; k < 3; k++) {
            vel[k] = p->base[k] * p->speed;
            p->pos[k] += vel[k] * dt;
        }
        dx = p->pos[0] - eye[0], dz = p->pos[2] - eye[2];
        if (p->pos[1] <= p->ground) {   /* its ground */
            float at[3] = {p->pos[0], p->ground, p->pos[2]};
            splashAt(v, eye, fw, at);
            p->alive = 0;
            continue;
        }
        if (carHit(p->pos, at, cv)) {   /* a car's wheel or body */
            s_carHits++;
            splashCar(v, eye, fw, at, cv);
            p->alive = 0;
            continue;
        }
        if (eye[1] - p->pos[1] > 12.0f || dx * dx + dz * dz > 45.0f * 45.0f) {   /* left behind */
            p->alive = 0;
            continue;
        }
        streak(p, vel, v->v2);
        v->alive++;
    }
    carRain(v, eye, fw, dt);
    for (i = 0; i < W_SPLASHES; i++) {
        WPART *p = &v->splash[i];
        if (!p->alive)
            continue;
        p->base[1] -= 9.81f * dt;
        for (k = 0; k < 3; k++)
            p->pos[k] += p->base[k] * dt;
        p->dir[0] = p->base[0], p->dir[1] = p->base[1], p->dir[2] = p->base[2];
        norm3(p->dir);
        if (p->time > RP_EX_TIME * 1.5f)
            p->alive = 0;
        p->time += dt;
    }
}

static void partDraw(R3D_CAMERA *cam, const float *rt, const WPART *p, RENDMAT *m)
{
    RENDVERTEX v[4];
    float vp[3], z, w, a, side[3], end[3], lit[3];
    unsigned head, grey;
    int k, lamp;
    camPointToView(cam, p->pos, vp);
    if ((z = vp[2]) < RP_NEAR_Z * 0.5f)
        return;
    z -= RP_NEAR_Z * 0.5f;
    w = z < 5.0f ? 0.1f + 0.08f * z : z < 20.0f ? 0.5f + 0.1004f * (z - 5.0f) : 2.0f;
    w *= 0.7f;
    a = p->alpha * (1.0f - 0.025f * vp[2]);
    if (a <= 0.5f)
        return;
    grey = RP_GREY << 16 | RP_GREY << 8 | RP_GREY;
    /* (the user 2026-12-04: "a vihar esojeben az autok lampaja tudja megvilagitani az esot") with the lamps on (the
     * storm, night.c) a drop takes the light at its place as the dust does (part.c): the storm's own light, and
     * W_LAMP_GAIN times the lamps' that reach it, which also makes it less see-through - the drops glitter in a
     * headlamp's cone and turn red behind a braking car. Drawn unlit: the quad is laid out here, the shaders'
     * lights have no world place for it */
    if ((lamp = nightLightAt(p->pos, lit)) != 0) {
        const float *amb = nightLight();
        float most = 0.0f;
        grey = 0;
        for (k = 0; k < 3; k++) {
            float l = lit[k] - amb[k], x;
            l = l > 0.0f ? l : 0.0f;
            most = l > most ? l : most;
            x = (float)RP_GREY * (amb[k] + W_LAMP_GAIN * l);
            grey |= (unsigned)(x > 255.0f ? 255.0f : x) << (16 - 8 * k);
        }
        a *= 1.0f + W_LAMP_ALPHA * (most > 1.0f ? 1.0f : most);
    }
    head = (unsigned)(a > 255.0f ? 255.0f : a) << 24 | grey;
    for (k = 0; k < 3; k++) {
        side[k] = rt[k] * -p->sizeX * w;
        end[k] = p->pos[k] + p->dir[k] * p->sizeY;
    }
    memset(v, 0, sizeof(v));
    for (k = 0; k < 3; k++) {
        (&v[0].x)[k] = p->pos[k] + side[k];
        (&v[1].x)[k] = p->pos[k] - side[k];
        (&v[2].x)[k] = end[k] - side[k];
        (&v[3].x)[k] = end[k] + side[k];
    }
    v[0].color = v[1].color = head;
    v[2].color = v[3].color = grey;
    if (lamp)
        d8NightUnlit(1);
    rendPolyWorld(cam, 4, v, 0, m);
    if (lamp)
        d8NightUnlit(0);
}

float weatherRainStrength(void)
{
    return s_cur && s_cur->rain ? s_strength : 0.0f;
}

#ifdef RC_NATIVE_RENDER
void weatherRainNow(float *strength, float *fall)
{
    *strength = s_cur && s_cur->rain ? s_strength : 0.0f;
    *fall = s_cur && s_cur->rainFall > 0.5f ? s_cur->rainFall : W_FALL;
}

#endif
void weatherViewRain(R3D_CAMERA *cam, int index, int step)
{
    WVIEW *v;
    RENDMAT m;
    float rt[3];
    int cap, i;
#ifdef RC_NATIVE_RENDER             /* (native renderer, [Weather] Snow3D: the snow in the world instead of the flakes) */
    if (s_cur && s_cur->snow && !nsnowView(cam, index, step))
#else
    if (s_cur && s_cur->snow)
#endif
        snowViewFlakes(cam, index, step);
    if (!s_cur || !s_cur->rain || !cam || index < 0 || index >= W_VIEWS)
        return;
    v = &s_view[index];
    cap = s_cur->rainDrops > 0 ? s_cur->rainDrops : W_DROPS;
    if (step) {
        float dt = g_gmp.idle ? 0.0f : g_gmp.dt;
        if (dt > 0.1f)
            dt = 0.1f;
        if (dt > 0.0f)
            viewMove(v, cam, dt);
        if (index == 0) {
            rainSound(v->alive, cap / 2);
            if ((s_logIn -= dt) <= 0.0f) {
                logLevel(6, "WTHR: view 0: strength %.2f, %i drops alive, %i made / %i covered (5 s), ground %.2f "
                         "(eye %.2f), on cars %i hits / %i splashes\n", (double)s_strength, v->alive, s_made,
                         s_covered, (double)v->groundY, (double)v->last[1], s_carHits, s_carSplash);
                s_made = s_covered = s_carHits = s_carSplash = 0;
                s_logIn = 5.0f;
            }
        }
    }
#ifdef RC_NATIVE_RENDER             /* (native renderer, [Weather] Rain3D: the rain in the world instead; CarWater) */
    if (nrainView(cam, index, step))
        return;
#endif
    memset(&m, 0, sizeof(m));
    m.flags = RENDF_BLEND | RENDF_BLEND_ALPHA | 0x400000u;     /* untextured, alpha blended, both sides */
    camGetBasis(cam, NULL, NULL, rt, NULL);
    for (i = 0; i < cap; i++)
        if (v->drop[i].alive)
            partDraw(cam, rt, &v->drop[i], &m);
    for (i = 0; i < W_SPLASHES; i++)
        if (v->splash[i].alive)
            partDraw(cam, rt, &v->splash[i], &m);
}

/* the overcast's darker light over the finished view, a script's veil (rc.veil), and the lightning */
void weatherViewVeil(R3D_CAMERA *cam)
{
    static const float full[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    unsigned a, sv = luaFxVeil();
    (void)cam;
    if (sv >> 24)                   /* (a script's veil: under the HUD, which is drawn later) */
        r2dRect(full, sv, 4);
    if (!s_cur)
        return;
    if (s_cur->veilAlpha > 0.0f) {  /* (the weather's veil; a rain's darker as it grows) */
        float va = s_cur->veilAlpha * (s_cur->veilByRain ? 0.6f + 0.4f * s_strength : 1.0f);
        a = (unsigned)(va > 255.0f ? 255.0f : va);
        r2dRect(full, a << 24 | (s_cur->veilColor & 0xffffffu), 4);
    }
    if (s_flash > 0.0f) {
        unsigned k = (unsigned)(s_flash * 0.55f * 255.0f);
        r2dRect(full, k << 24 | k << 16 | k << 8 | k, 2);   /* additive white */
    }
}

/* 'WTHR' */
static int weatherProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_TIMER_CLASS:
        return 1;
    case GMP_INIT_APP:
        s_active = WEATHER_CLEAR;
        s_cur = NULL;
        s_choice = WEATHER_CLEAR;   /* (the rows start on Default: the track's own weather) */
        return 1;
    case GMP_TERM_APP:
        mapEnd();
        soundsFree();
        return 1;
    case GMP_INIT_MAP:
        mapStart((const GMMAP *)param);
        ufoMapStart((const GMMAP *)param);  /* (the extension mod's PS2 UFOs, ufo.c: any weather) */
        periscopeMapStart();
        return 1;
    case GMP_TERM_MAP:
        mapEnd();
        ufoMapEnd();
        periscopeMapEnd();
        netSyncMapEnd();
        return 1;
    }
    if (!self)
        return 0;
    switch (msg) {
    case GMP_CREATE:
    case GMP_DESTROY:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    case GMP_TIMER:
        frame();
        return 1;
    }
    return 0;
}

/* game event 0xb (with the original's addresses; flags 1 as 'FOG$') */
int weatherCreateAddress(void)
{
    return gmpCreateAddress(GMP_FOURCC('W', 'T', 'H', 'R'), 0, GMPA_CLASS_TICK, weatherProc, NULL, 0x16) != NULL;
}
