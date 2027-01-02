/* The race's weather (not in the PC original; src\modern\weather.c; the user's requests of 2026-12-03 .. 05). Since
 * 2026-12-05 (the user: "the exe holds only the Lua; the rest is in the mod") the exe knows no weather of its own:
 * it is an engine of weather effects - the PS2 Smash Cars' rain (drops, splashes, its sound), lightning and thunder,
 * the fog's colour and thickness, the sky pictures turned grey, a veil over the view, the tyres' grip, the people and
 * animals left out, the night's moon and the cars' lamps (night.c), the snow, its cover and the frozen water
 * (snow.c) - and a mod's script names the weathers and their parameters with rc.registerWeather (luamod.c; the
 * extension mod's scripts\weather.lua, research\ps2\mod_ext, has Rain, Storm, Fog, Night and Snow). The Quick race page and the
 * network lobby show a Weather row ([Weather] Weather=1) when a mod registered at least one: Default (0, the track's
 * own weather, no change) and the registered ones in the mods' order. A network race takes the host's by its id
 * (session TLVs 'WTHR' the index, 'WTID' the id). */
#ifndef WEATHER_H
#define WEATHER_H

#define WEATHER_CLEAR 0                     /* Default: the track's own weather */
#define WEATHER_MAX 16                      /* the row's values: Default and up to 15 registered */
#define WEATHER_THUNDERS 4

typedef struct WEATHERDEF {
    char id[32];                            /* letters, digits, _ . - */
    char name[4][64];                       /* UTF-8, en / hu / ru / pl ("" : the English one) */
    char owner[260];                        /* the mod that registered it */
    int ownerZip;
    /* rain (the PS2 rain, weather.c) */
    int rain;
    int rainDrops;                          /* drops alive per view at most (700; up to 1400) */
    float rainFall;                         /* m/s (7.5) */
    int rainFull;                           /* 1: always at full strength; 0: the PS2's 60 s wave */
    float rainCarSplashes;                  /* splashes a second on each near car at full strength (50) */
    float rainSizeMin, rainSizeMean, rainSizeMax;   /* the drops' diameters (mm; 0.5, 1.3, 4) (this and the next two:
                                             * the native renderer's [Weather] Rain3D) */
    float rainWind;                         /* how much the wind slants it (1) */
    float rainDrips;                        /* how much the roofs' edges drip (1; 0 not at all) */
    float rainDust;                         /* how much of the wheels' and shots' dust is left on the wet ground (0) */
    float rainVolume;                       /* dB of the rain's loop at full strength (-5) */
    char rainSound[32];                     /* a mod sound's name (sounds\<name>.wav/.ogg/.mp3/.au), else a made one */
    /* lightning */
    int lightning;
    float strikeMin, strikeMax;             /* s between strikes (5 .. 14) */
    char thunder[WEATHER_THUNDERS][32];     /* mod sounds, one at random; none found: a made rumble */
    int nThunder;
    /* the look */
    char texSuffix[16];                     /* "<texture><suffix>" taken first where a mod has it ("_rain"), "" none */
    int skyTint;                            /* sky / cloud pictures turned grey as they load */
    float skyKeep, skyDark;                 /* the colour kept (0 .. 1), the brightness */
    int fog;
    unsigned fogColor;                      /* 0xRRGGBB */
    float fogBlend, fogDensity;             /* the level fog's colour this much towards fogColor; density added */
    unsigned veilColor;                     /* 0xRRGGBB over the view */
    float veilAlpha;                        /* 0 .. 255 */
    int veilByRain;                         /* the veil's alpha x (0.6 + 0.4 x the rain's strength) */
    int overcast;                           /* no sun disc / flare, soft overcast shadows */
    float grip;                             /* the tyres' grip factor ([Weather] WeatherGrip=1) */
    int hideNpcs;                           /* people and animals left out ([Weather] WeatherNpcs=0) */
    char hideList[8][32];                   /* ... only these classes or models of them (hideNpcs 2) */
    /* the night (night.c) */
    int lamps;                              /* the cars' lamps, lamp glass and emissive textures lit */
    int moon;                               /* the moon instead of the sun (with lamps) */
    float light[3];                         /* the surfaces' own light kept (rgb 0 .. 1) */
    /* the snow (snow.c) */
    int snow;
    int snowFlakes;                         /* falling flakes per view (2400; up to 4000), 0 none */
    float snowCover, snowCoverMax, snowCoverTime;   /* the white cover at the start, its last, seconds between */
    int freeze;                             /* the water frozen: ice that carries the cars */
    float snowGrip, iceGrip;                /* grip on snow ([Weather] WeatherGrip=1), on ice (always) */
    float snowSpin, iceSpin;                /* m/s under which a wheel spins when pulling away (4 when dry) */
    int tracks;                             /* every surface keeps the tyre tracks, of all four wheels */
    int dust;                               /* the wheels throw dust of dustColor on every surface */
    unsigned dustColor;                     /* 0xRRGGBB */
    float snowCarFill;                      /* Snow3D: seconds of snowfall until most of a standing car is covered (300) */
    float snowTrackFill;                    /* DepthTracks: seconds until the falling snow has filled a track (180) */
} WEATHERDEF;

struct R3D_CAMERA;

int weatherCreateAddress(void);             /* game event 0xb: 'WTHR' (the map's start / end, the frame) */
/* the registry (luamod.c rc.registerWeather): 0 out of room; a known id is replaced */
int weatherRegister(const WEATHERDEF *d);
void weatherUnregisterOwner(const char *owner, int zip);
int weatherCount(void);                     /* the row's values: 1 + the registered */
int weatherFind(const char *id);            /* the value of an id ("default" 0), -1 unknown */
const char *weatherId(int w);               /* "default" for 0, NULL out of range */
const char *weatherRowName(int w);          /* the row's text in the game's language and code page */
int weatherRowShown(void);                  /* [Weather] Weather=1 and a weather registered */
const WEATHERDEF *weatherDef(void);         /* this map's weather, NULL: Default */

int weatherChoice(void);                    /* the Quick race page's choice (0 .. weatherCount() - 1) */
void weatherChoose(int w);
int weatherActive(void);                    /* this race's weather (WEATHER_CLEAR outside a Quick race) */
struct R3DOBJ;
float weatherPropLight(const struct R3DOBJ *o);       /* weather.c: the light of the level's things that have no light map, 1 the original's */
int weatherOvercast(void);                  /* no sun disc / flare, overcast shadows */
int weatherNight(void);                     /* the moon instead of the sun */
int weatherLamps(void);                     /* the cars' lamps lit (the road cars' too) */
int weatherHidesClass(const char *clsName, const char *model); /* LOAD_INST: a game object class left out (people, animals) */
const char *weatherTexAlt(const char *name);    /* tex.c: "<name><suffix>" to look for first, or NULL */
struct csiPICTURE;
struct csiPICTURE *weatherSkyPicture(const char *name, const char *path, struct csiPICTURE *pic);   /* tex.c */
float weatherDust(void);                    /* cardust.c, burst.c: the share of the dust the ground gives (0 in rain) */
float weatherGrip(void);                    /* carphys.c: the tyres' grip factor (exactly 1 when dry) */
void weatherFog(unsigned *color, float *density);   /* fog.c: the fog of the weather */
void weatherViewRain(struct R3D_CAMERA *cam, int index, int step);  /* gmscene.c: a view's rain (step: it moves) */
void weatherViewVeil(struct R3D_CAMERA *cam);   /* gmscene.c: the darker sky and the lightning over a view */

#ifdef RC_NATIVE_RENDER
/* nrain.c: the rain's strength now (0 .. 1), the drops' speed (m/s) */
void weatherRainNow(float *strength, float *fall);
#endif
unsigned char *weatherModSound(const char *name, unsigned *size);   /* a mod's sounds\<name>.*, a WAVE (memFree), NULL */
float weatherRainStrength(void);            /* sndamb.c: 0 .. 1 */
void weatherNetStrike(const unsigned char *data, int len);     /* netsync.c: the host's lightning */
#endif
