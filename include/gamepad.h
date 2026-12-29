/* Modern gamepads ([Controls] Gamepad, not in the original): Xbox controllers through XInput, DualShock 4 and
 * DualSense through raw HID (src\modern\gamepad.c, the reports in src\modern\padhid.c). Every pad is a joystick
 * device of the input layer (src\core\gminput.c) with the original joystick's key codes (src\core\inpjoy.c). */
#ifndef GAMEPAD_H
#define GAMEPAD_H

#include "gminput.h"

#define PAD_SLOTS 4

/* the pads' buttons, in the Xbox order (DirectInput's button numbers of an Xbox controller; the Sony pads mapped by
 * function: Cross = A, Circle = B, Square = X, Triangle = Y, Share / Create = Back, Options = Start) */
enum {
    PADB_A = 1 << 0, PADB_B = 1 << 1, PADB_X = 1 << 2, PADB_Y = 1 << 3, PADB_LB = 1 << 4, PADB_RB = 1 << 5,
    PADB_BACK = 1 << 6, PADB_START = 1 << 7, PADB_LS = 1 << 8, PADB_RS = 1 << 9, PADB_GUIDE = 1 << 10,
    PADB_PAD = 1 << 11, PADB_MUTE = 1 << 12
};

typedef struct PADSTATE {           /* one pad's input, normalised */
    float lx, ly, rx, ry;           /* -1 .. 1, y positive down (as DirectInput's) */
    float lt, rt;                   /* 0 .. 1 */
    unsigned buttons;               /* PADB_* */
    int dpad;                       /* -1 centred, 0 .. 7: up, up-right, right, .. up-left */
} PADSTATE;

typedef struct PADOUT {             /* what goes to a pad */
    float low, high;                /* the motors 0 .. 1: the heavy (left) and the light (right) one */
    unsigned char r, g, b;          /* the light bar */
    int light;                      /* the light bar is set */
    int triggers;                   /* the trigger effects are set (DualSense) */
    unsigned char trigR[11], trigL[11];     /* DualSense trigger effects (mode, parameters) */
    int first;                      /* the first report: the DualSense's start-up light bar released */
    int playerLeds;                 /* DualSense player LEDs (bits 0 .. 4), 0: left alone */
    int ledsOff;                    /* DualSense: the player LEDs set to none (the reset; playerLeds 0) */
    int noVib;                      /* DualSense: the vibration flags left out (PadHaptics: the coils free for 0x32) */
    int speaker;                    /* DualSense, USB: its audio goes to the speaker (PadSpeaker) */
} PADOUT;

enum { PADHID_DS4 = 1, PADHID_DUALSENSE };

/* padhid.c: the Sony pads' reports (harness\inptest.c tests them with made-up reports) */
int padHidKind(unsigned short vid, unsigned short pid);     /* PADHID_* or 0 */
int padHidParse(int kind, int bt, const unsigned char *rep, int len, PADSTATE *out);
int padHidOutput(int kind, int bt, const PADOUT *o, unsigned seq, unsigned char *buf, int size);
/* the final report when the game lets the pad go: motors 0, trigger effects off, the light bar's default blue,
 * (DualSense) no player LED; the length as padHidOutput's */
int padHidResetOutput(int kind, int bt, unsigned seq, unsigned char *buf, int size);
/* the DualSense's Bluetooth haptics report 0x32 (protocol after SAxense): 32 frames of s8 stereo at 3000 Hz */
int padHidHapticsReport(unsigned char counter, const signed char *pcm, unsigned char *buf, int size);
void padToJoyState(const PADSTATE *p, float deadZone, INPJOYSTATE *s);
/* the DualSense's trigger effects (11 bytes: the mode, its parameters); zones: the ten parts of the travel, each 0
 * (free) .. 8 */
void padTrigOff(unsigned char *o);
void padTrigFeedback(unsigned char *o, const int *zones);               /* a resistance */
void padTrigWeapon(unsigned char *o, int start, int end, int strength); /* a point to press through (2 .. 7, .. 8) */
void padTrigVibration(unsigned char *o, const int *zones, int hz);

/* gamepad.c */
void padInit(void);
void padTerm(void);
/* every connected pad handed back now (motors 0, triggers free, default light bar), nothing more sent after it:
 * padTerm, the window's close, the crash filter, the -dev console's close */
void padResetAll(const char *why);
void padFrame(void);
void padTestState(const PADSTATE *st);  /* rebuild only (test aid, dev `pad`): slot 0's input replaced; NULL: off */
void padRescan(void);
int padActiveSlot(void);
int padInputOn(void);               /* this process owns the foreground window: the pads act (logged on change) */            /* outside the split screen: player 1's pad (the one used last) */
int padIntroSkip(void);             /* intro.c: a pad's A / B / Start just pressed (the game in front) */
INPDEV *padDevice(int slot);
int padConnected(int slot);
const char *padHidPath(int slot, int *kind, int *bt);  /* a Sony pad's HID path (PadSpeaker), NULL: none */
int padState(int slot, PADSTATE *out, int *kind);       /* (Lua rc.input.pad) the state now; kind 0 XInput */

/* padspk.c ([Controls] PadSpeaker, not in the original): sounds through the Sony pads' own audio endpoint (USB) */
struct SNDCHAN;
struct COLLOBJ;
struct R3DINST;
#define PAD_RIGHT_SIGN (-1.0f)      /* a car matrix's x axis points to the car's left: a place along it x this is to the right */
void padSpeakerShot(struct SNDCHAN *bullet, int first, const float *point, struct COLLOBJ *hitCar,
                    const struct R3DINST *shooter);     /* burst.c; shooter NULL: not known */
int padSpeakerPlay(int player, const char *key, const unsigned char *wave, unsigned size, float gain); /* RIFF WAVE */
int padSpeakerPlayGame(int player, const char *name, float gain);   /* a game sound by name; 1 played */
/* .. the sounds of what a player's car hits, as the game plays them */
struct CARPHYS;
enum { PADHS_CAR, PADHS_OBJECT, PADHS_LEVEL, PADHS_GROUPS };    /* the car's own hit sounds (carsnd.c) */
float padHitStrength(int kind, float kmh);  /* gamepad.c: 0 .. 1 by the kind's speeds (PADHIT_*) */
void padSpeakerNote(const struct CARPHYS *c, int kind, float kmh);  /* a contact; kmh < 0: the car's own speed */
void padHitSound(const struct CARPHYS *c, struct SNDCHAN *ch, int index, int kind, float kmh, int ms);
void padHitCarSound(const struct CARPHYS *c, struct SNDCHAN *ch, int index, int group);
void padSpeakerHit(int player, struct SNDCHAN *ch, int index, float k, float dB, float pitch, float gain, float cutHz);
void padSpeakerFrame(void);         /* gamepad.c padFrame: the endpoints fed */
/* [Controls] PadHaptics: the DualSense's voice coils (Bluetooth report 0x32, USB channels 3 / 4); 1 played */
int padHapticsPlay(int player, const char *key, const unsigned char *wave, unsigned size, float gain);
int padHapticsPlayGame(int player, const char *name, float gain);
void padHapticsSilence(void);       /* every haptics dropped at once (padResetAll: the exit) */
struct PFXCAR;
void padHapticsAwake(int player, int menu, float seconds);  /* its stream runs on in silence */
void padHapticsCar(int player, const struct PFXCAR *c);     /* the car's state for the synthesis (padfx.c) */
int padHapticsEvent(int player, int ev, float strength, float side, float front, float seconds);  /* PFXE_*; 1 felt */
int padHapticsLive(int player);     /* the player's DualSense takes the haptics now: its motors stay at 0 */
void padCountdown(int n);           /* glex.c Show3 / Show2 / Show1 / StartRace: 3, 2, 1, 0 (CountdownRumble) */
/* the menus felt in the pad (HapticsMenu): around the frame's actions to the top screen (gminput.c), so the pad tells what
 * they did there - never what the mouse, the keyboard or the game itself does */
struct GMPADDR;
void padMenuBegin(struct GMPADDR *top);
void padMenuEnd(void);
void padMenuSound(int sound);       /* gmr.c gmrPlaySound's kinds */
void padMenuAct(int act);           /* a widget: 1 accepted, 2 gone back */
void padWeather(float rain, float wind);    /* weather.c, every frame of a weather: 0 .. 1 */
void padThunder(void);              /* weather.c: a thunder begins */
/* the test sink (rebuild only, default off; gamepad.c): RCCARSRE_PADSINK=<folder>[|<ds-bt|ds-usb|ds4|xbox>[|live]] - no
 * real pad is opened at all; a made-up one stands in slot 0 and what it would get goes to files in the folder */
int padSinkOn(void);
int padSinkLive(void);              /* the haptics through the worker thread in real time, not by the game's clock */
int padSinkFront(void);             /* the sink's pretended focus */
double padSinkTime(void);           /* the game's clock: the frames' dt summed, seconds */
const char *padSinkDir(void);
void padSpeakerTerm(void);          /* gamepad.c padTerm */
unsigned padButtonsHeld(int slot);          /* PADB_* held now (0: no pad) */
int padRightStick(int slot, float *x, float *y);    /* the right stick past the dead zone; 0: no pad */
void padSetMode(int race);
void padSetDeadZone(float dz);
void padRumble(int slot, float low, float high, float seconds);
struct CARPHYS;
struct RACECAR;
/* a player's car after its steps: slot 0 player 1's pad, 1 player 2's (the split screen) */
void padRaceFeedback(int slot, const struct CARPHYS *c, const struct RACECAR *rc, float dt);
/* the contacts a car's response answered (called by the responses; only the players' cars rumble, each its pad) */
enum {
    PADHIT_CAR, PADHIT_STONE, PADHIT_PERSON, PADHIT_CRAB, PADHIT_DOG, PADHIT_SPIDER, PADHIT_GUARD, PADHIT_ROADCAR,
    PADHIT_WALL, PADHIT_GROUND, PADHIT_BULLET, PADHIT_KINDS
};
void padContact(const struct CARPHYS *c, int kind, float kmh);
void padContactProp(const struct CARPHYS *c, const char *sound, float kmh);  /* a loose object, by its hit sound's name */
/* the mods' Lua scripts (src\modern\luamod.c), per local player 0 / 1; Rumble / LightBar / AdaptiveTriggers of the
 * player's ini still win. 1: the pad can show it now */
int padScriptRumble(int player, float strength, float seconds);
int padScriptLightBar(int player, int on, int r, int g, int b);
int padScriptTriggers(int player, const unsigned char *right, const unsigned char *left);  /* 11 bytes each */
void padScriptReset(void);

#endif
