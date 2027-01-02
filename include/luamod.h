/* The mods' Lua scripts (modern, not in the original game; src\modern\luamod.c, RcCarsRe.ini [Mods] LuaScripts /
 * LuaBudget, docs\modding\LUA_SCRIPTING.en.md). Every hook below returns at once when no script runs, so the game
 * behaves as without them. A script reads the game and acts locally (the HUD, sounds, the log, its own settings and
 * stats files, this machine's camera, fog, sun, lights, water and pad feedback); the script of the running game mode
 * also decides about the race (luamode.h). */
#ifndef LUAMOD_H
#define LUAMOD_H

struct RACERREC;

/* gmwin.c: once a frame after the gmp frame (the first call loads the scripts), and after GMP_RENDER (the HUD
 * items queued this frame drawn, then dropped) */
void luaModsFrame(float dt);
void luaModsDraw(void);
/* gminit.c: at the exit (the states closed, their textures and one-shot sounds freed) */
void luaModsTerm(void);

/* API 1.32: load a relative CarProfiles filename through the active mode's private folder. Returns 0 when no
 * scoped folder is active, 1 when data was loaded, -1 when a scoped file is missing (no normal-profile fallback). */
int luaModeCarProfileRead(const char *relativePath, unsigned char **data, unsigned *size);
/* modreload.c (the Mods screen's live Apply): every state closed, the scripts of the new mod set loaded; the count */
int luaModsReload(void);

/* the race's events (car = the racer's index, 0 ..; the scripts see 1 ..) */
void luaEvRaceStart(void);                          /* racelogic.c 0x4e9fc0 (GO) */
void luaEvRaceAgain(void);                          /* racelogic.c 0x27e "Race again": the scripts released (1.4) */
void luaEvRaceEnd(int n, const struct RACERREC *tab);   /* racelogic.c 0x4a5210 (the finish script), once a race */
void luaEvLap(int car, int lap, float lapTime);     /* racelogic.c 0x4eab90 (a lap closed) */
void luaEvCheckpoint(int car, int cp);              /* racelogic.c 0x4eaa40 (cp_<cp> passed, 1 ..) */
void luaEvHit(int car, int strength);               /* racers.c racerHitAward: 1 "Hit!", 2 "Great hit!" */
void luaEvObjectHit(int car, const char *name);     /* racers.c 0x534050 (a car knocks a loose object; API 1.9) */
/* API 1.9: the mods' main menu entries (rc.registerMenu; src\game\menumain.c): the count (0 .. 2), entry i's label in
 * the game's code page, and its press */
int luaMenuCount(void);
#define LUA_MENU_CHAMP 2       /* separate slot after the two main-menu entries */
void luaMenuLabel(int i, char *out, int size);
void luaMenuSelect(int i);
void luaEvWater(int car);                           /* racers.c 0x508b80 (the car came into the water) */
void luaEvRespawn(int car);                         /* racers.c 0x508cc0's rest (the car was put back) */
/* API 1.1 */
void luaEvCarStep(int car, int onGround, int boosting, float dt);  /* racers.c 0x4f6fa0: a car after its steps
                                                                     * (onBoost, onJump, onLand) */
/* API 1.25: racers.c, a local player's car touched down after at least 0.3 s without a wheel contact (onLanding):
 * the airtime, the turns pitch / roll / yaw of it (src\modern\airtrick.c) and its up axis . the world's up */
void luaEvLanding(int car, float airTime, const float *turns, float upDot);
void luaEvCollision(int car1, int car2, float kmh);  /* racers.c 0x533b00 (car-car; kmh: the closing speed) */
struct COLLOBJ;
void luaEvRoadcarHit(const struct COLLOBJ *car, float kmh); /* roadcar.c 0x5349f0 (a car against a road car) */
void luaEvDogAttack(const struct COLLOBJ *car);     /* dog.c 0x519570 (the dog starts its "attack": the bark) */
void luaEvPause(int on, int quick);                 /* racepause.c 0x4caa60 / 0x4c73d0 / the race screen's Esc */
void luaEvChat(const char *text, int split);        /* chat.c chatStoreNet (a network chat line, read only) */
int luaModeStartHeld(void);                         /* (API 1.13) rc.mode.holdStart: glex.c waits before Show3 */
void luaEvCountdown(int n);                         /* glex.c Show3 / Show2 / Show1 / StartRace: 3, 2, 1, 0 */

/* API 1.29: menuplayer.c "created", menuchamp.c "newchampionship"; name in the game's code page (onProfile) */
void luaEvProfile(const char *event, const char *name);

/* API 1.4 (the game modes, src\modern\luamode.c): the current language (0 en, 1 hu, 2 ru, 3 pl; another one: 0)
 * and a UTF-8 text into the game font's code page of that language */
int luaLangIndex(void);
void luaTextToGame(const char *utf8, char *out, int size);

#ifdef RC_NATIVE_RENDER
/* API 1.27 (native renderer only for now): the top screen's name as onMenu gives it (menu3d.c), onMenu3dFrame(dt) while a
 * menu scene shows, and (hotreload.c) the scripts' HUD pictures dropped so that they are read again */
const char *luaMenuScreen(void);
void luaEvMenu3dFrame(float dt);
void luaModsDropPictures(void);
int luaModCallRef(const char *mod, int ref, const char *what);  /* (menu3d.c) a kept function of the mod */
#endif

/* devmode.c: the console's `lua [<mod>] <code>` */
void luaDevCommand(const char *args);

/* the Mods screen's per-mod settings page (src\game\menumodopts.c): the options a loaded mod's script declared with
 * rc.options. name / zip: the mod as modfs lists it */
enum { LUAOPT_BOOL, LUAOPT_SLIDER, LUAOPT_ENUM };
#define LUAOPT_VALUES 16
typedef struct LUAOPTION {
    char key[64];
    int type;                       /* LUAOPT_* */
    char label[128];                /* in the game's code page */
    char def[128];                  /* the default as stored ("true" / "false", a number, an enum value) */
    double min, max, step;          /* slider */
    int nValues;                    /* enum */
    char values[LUAOPT_VALUES][64]; /* enum: the stored values */
    char shown[LUAOPT_VALUES][64];  /* enum: their texts in the game's code page */
    int perPlayer;                  /* (API 1.5) perPlayer = true: every machine its own value in a network race of
                                     * the mod's mode (else the host's value counts for everybody) */
} LUAOPTION;
int luaModOptions(const char *name, int zip, const LUAOPTION **out);    /* the count, 0 none */
void luaModOptionGet(const char *name, int zip, int i, char *value, int size);  /* stored, else the default */
void luaModOptionSet(const char *name, int zip, int i, const char *value);   /* written, onOptionChanged called */

#endif
