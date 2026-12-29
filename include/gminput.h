/* Input: the action maps, the devices and the 'GINP' address (src\core\gminput.c), the joystick device's arithmetic
 * (src\core\inpjoy.c), the DirectInput joysticks (src\core\inpdi.c), the modern gamepads (src\modern\gamepad.c), the
 * mouse address 'GMSI' (src\game\gmsi.c). */
#ifndef GMINPUT_H
#define GMINPUT_H

#include <windows.h>

/* the actions of the menus (0x491480) */
enum {
    INP_LEFT = 1, INP_RIGHT, INP_UP, INP_DOWN, INP_HOME, INP_END, INP_PGUP, INP_PGDN, INP_TAB, INP_SHIFT_TAB,
    INP_ENTER, INP_ESC, INP_SPACE, INP_BACKSPACE, INP_INSERT, INP_DELETE, INP_ALT_ENTER,
    INP_PAD_B,                      /* rebuild only ([Controls] Gamepad): the pad's B / Circle, Esc in the menus */
    INP_ACTIONS
};

/* the race's hot keys (the map 0x14ab5c4, 0x4e3280 at 0x4e446c .. 0x4e4758; read by the race screen's 0x6f,
 * 0x4c8d71): Esc, Pause, Space, the keys 1 .. 7, F8 (with -dev only), F7 - the keyboard, mode 1 (on the press) */
enum {
    INPK_ESC = 1, INPK_PAUSE, INPK_RESUME, INPK_MSG1, INPK_MSG7 = INPK_MSG1 + 6, INPK_DEVQUIT, INPK_SHOT
};

#define INP_MAP_ACTIONS 100         /* 0x490c30: every map has 100 actions */
#define INP_MAXKEYS 0x69            /* the keyboard's key values (0x49c810); the joystick has 0x3b (0x49bd50) */
#define INP_JOYKEYS 0x3b
#define INP_MAXDEV 10               /* 0x49b2a0: the device manager takes ten devices */

enum { INPDEV_KEYBOARD = 1, INPDEV_MOUSE = 2, INPDEV_JOYSTICK = 3 };     /* the devices' type (vtable + 0x10) */
enum { INPB_KEYBOARD, INPB_DINPUT, INPB_XINPUT, INPB_HID };              /* rebuild only: the device's backend */

typedef struct INPDEV {             /* the device classes 0x49c320 (keyboard), 0x49b690 (joystick): the parts used */
    int type;                       /* vtable + 0x10 */
    int enabled;                    /* + 0x04 (0x49b650 sets it, 0x49b660 reads it) */
    int nKeys;                      /* vtable + 0x28 */
    float cur[INP_MAXKEYS];         /* this frame's key values (keyboard + 0x41c, joystick + 0x264) */
    float prev[INP_MAXKEYS];        /* the last frame's (+ 0x5c0 / + 0x350) */
    float rest[INP_MAXKEYS];        /* the values at a binding capture's start (+ 0x764 / + 0x43c, 0x49c2b0) */
    int nRest;                      /* + 0x908 / + 0x528 the keys still at their rest value */
    float deadZone;                 /* joystick + 0x25c the setting 4 / 100 (0x49b910) */
    float sens;                     /* joystick + 0x260 the setting 3 / 100 (no reader traced) */
    int setting6;                   /* joystick + 0x258 the setting 6 */
    char name[260];                 /* vtable + 0x0c: the product name (joystick + 0x138, DIDEVICEINSTANCE) */
    int backend;                    /* rebuild only: INPB_* */
    int connected;                  /* rebuild only: a modern pad slot holds a controller */
    int slot;                       /* rebuild only: the modern pads' order (0: player 1's) */
    unsigned char down[INP_MAXKEYS];/* rebuild only: the keyboard's keys that went down since the last frame */
    void *impl;                     /* rebuild only: the backend's data */
} INPDEV;

typedef struct INPBIND {            /* 0x18 bytes (0x490850 / 0x4831f0 / 0x490d20) */
    int count;                      /* + 0x00 the keys, 0: the slot is free */
    int key[3];                     /* + 0x04 the engine's key codes */
    int type;                       /* + 0x10 INPDEV_* (0x490870) */
    INPDEV *dev;                    /* + 0x14 one device, or NULL: any device of the type */
} INPBIND;

typedef struct INPACTION {          /* 0x6c bytes */
    INPBIND bind[4];                /* + 0x00 */
    int mode;                       /* + 0x60 0: while the keys give a value, 1: on a key's press, 2: digital */
    float value;                    /* + 0x64 the matched bindings' values summed (a binding: its keys' product) */
    unsigned flags;                 /* + 0x68 bit 0 fired, bit 1 an analogue key, bit 2 a key of flag 1, bit 3
                                     * digital (0x4910e0) */
} INPACTION;

#define INPA_PAD_B_ONLY 0x100       /* rebuild only: INP_ESC fired by the pad's B / Circle alone (racescr.c) */

typedef struct INPUTMAP {           /* 0x490c30: 0xc bytes */
    int count;                      /* + 0x00 100 */
    int maxCombo;                   /* + 0x04 the longest binding (0x491090) */
    INPACTION *act;                 /* + 0x08 */
} INPUTMAP;

extern INPUTMAP *g_inpMap;          /* 0x1490238 */

static __inline int inpFired(const INPUTMAP *m, int action)
{
    return m && action >= 0 && action < m->count && (m->act[action].flags & 1);
}

struct CARCTRL;

void inpKeyMessage(UINT msg, WPARAM wp, LPARAM lp);
int inpKeyHeld(int key);
int inpKeyHeldDik(unsigned dik);    /* rebuild only: inpKeyHeld of a DIK code (0x49caf0's table) */
void inpKeyTestFocus(int on);       /* rebuild only, test aids: the keys count while the window is not in front */
void inpTapEsc(void);               /* rebuild only, the developer command `esc`: one Esc press in the next frame */
int inpCreateAddress(void);                                     /* 'GINP' 0x491280 */
void inpSetMode(int mode);          /* 0x4e5070's input part: 1 the menus, 2 a race (the layouts, the joysticks) */
void inpDeviceChange(void);         /* rebuild only: WM_DEVICECHANGE (the modern hot-plug) */
/* 0x4fc823 (the car's '$CAR' 0x6f): the player's race map refreshed and copied into car data + 0x574c */
void inpPlayerControls(int player, struct CARCTRL *ctrl);
int inpJoySens(int player);                                     /* Input/Joy1Sens / Joy2Sens (0x4f3220) */
int inpJoystickReady(int player);   /* the pause menu's Controls sliders: a joystick for the player */
int inpKeyboardDikBound(int player, unsigned dik);  /* rebuild only (developer mode): a race keyboard binding uses it */
/* rebuild only (MouseCamera): the device type (INPDEV_KEYBOARD / INPDEV_JOYSTICK) that produced the player's race
 * actions last within withinMs, 0 none; whether the player's race map has keyboard bindings */
int inpRecentDevice(int player, unsigned withinMs);
int inpMapHasKeyboard(int player);
/* rebuild only ([Controls] SplitInput, gminput.c): the keyboards by Raw Input (WM_INPUT), the split screen's keyboards
 * that pressed a key (0 outside the split screen), a player's pad slot there, the set-up screen's device line */
#include <windows.h>
void inpRawInput(LPARAM lp);
int inpSplitKeyboards(void);
int inpSplitPadSlot(int player);
void inpSplitDescribe(char *out, int size);
int inpPadCameraFree(int player);   /* (modern PadCamera) bit 0: the pad's right stick unbound, bit 1: R3 unbound */

/* the device list (gminput.c) for the backends */
INPDEV *inpDevAdd(int type, int backend, const char *name);
int inpDevCount(void);                                          /* 0x49b270 */
INPDEV *inpDevGet(int i);                                       /* 0x49b280 */

/* inpjoy.c: the joystick device's arithmetic (harness\inptest.c compares it with the original) */
typedef struct INPJOYSTATE {        /* DIJOYSTATE (0x110 bytes), what 0x49ba40 reads */
    long lX, lY, lZ, lRx, lRy, lRz; /* + 0x00 -10000 .. 10000 (DIPROP_RANGE of 0x49b690) */
    long slider[2];                 /* + 0x18 0 .. 10000 */
    unsigned long pov[4];           /* + 0x20 hundredths of a degree, 0xffff in the low word: centred */
    unsigned char button[32];       /* + 0x30 bit 7: down */
} INPJOYSTATE;

enum { JOYREAD_OK, JOYREAD_POLL_FAILED, JOYREAD_STATE_FAILED };
void joyFrame(INPDEV *d, const INPJOYSTATE *s, int status);    /* 0x49ba40 after the device calls */
unsigned joyKeyFlags(const INPDEV *d, int key);                 /* 0x49bd70 */
unsigned kbdKeyFlags(const INPDEV *d, int key);                 /* 0x49c830 */
unsigned inpKeyFlags(const INPDEV *d, int key);                 /* the device's vtable + 0x34 */
int joyDeadZoneDI(int setting, float *deadZone);                /* 0x49b910(4): DIPROP_DEADZONE's dwData */
void joyRestCapture(INPDEV *d);                                 /* 0x49c2b0 after its frame */
typedef unsigned (*INPKEYFLAGSFN)(void *dev, int key);
void inpMatchAction(int n, INPACTION *a, float *values, int type, void *dev, INPKEYFLAGSFN flags);  /* 0x4910e0 */
void inpMapClear(INPUTMAP *m);                                  /* 0x490ff0 */
int inpMapAdd(INPUTMAP *m, int action, const INPBIND *b);       /* 0x490d20 */
void inpMapMaxCombo(INPUTMAP *m);                               /* 0x491090 */
double carCtrlValue(float value, unsigned flags, int sens);     /* 0x4f3220 (src\phys\carctrl.c) */
void inpMapClearAction(INPUTMAP *m, int action);                /* 0x490e10 */
INPBIND *inpMapBind(INPUTMAP *m, int action, int idx);          /* 0x490dc0 */
int inpBindConflict(const INPBIND *a, const INPBIND *b);        /* 0x490890 */
void inpBindSetDev(INPBIND *b, INPDEV *dev);                    /* 0x490800 */
typedef const char *(*INPKEYNAMEFN)(INPDEV *dev, int key);      /* the device's vtable + 0x38 */
const char *inpBindText(const INPBIND *b, INPDEV *kbd, char sep, INPKEYNAMEFN name);   /* 0x490900 */
void inpCollectKeys(INPDEV *dev, const float *values, int nKeys, int *count, int *keys, int first, INPDEV *escDev,
                    int escKey);                                /* 0x49b540 */
void kbdRestCapture(INPDEV *d);                                 /* 0x49caa0 */
void kbdRestMask(INPDEV *d);                                    /* 0x49c690's end */

/* gminput.c: the binding capture of the Options page "Customize controls" (the device manager 0x49b1a0) */
void inpRestCapture(void);                                      /* 0x49b3e0 */
void inpCaptureStart(int escKey);                               /* 0x49b410 (the keyboard's escKey cancels) */
void inpCaptureStop(void);                                      /* 0x49b430 */
int inpCapture(INPDEV **dev, int *count, int *keys);            /* 0x49b440 */
INPDEV *inpKeyboard(void);                                      /* 0x49b3d0 */
const char *inpBindName(const INPBIND *b);                      /* 0x490900(manager, '+') with the devices' names */
INPUTMAP *inpRaceMap(int player);                               /* 0x14ab5c8 / 0x14ab5cc */
INPUTMAP *inpOwnMap(int player);                                /* 0x14ab5a8 / 0x14ab5ac */
INPUTMAP *inpLayoutMap(int layout);                             /* Player?Layout 0 .. 4 */
INPUTMAP *inpRaceKeys(void);        /* 0x14ab5c4 refreshed from the devices (0x490e50): the race's hot keys (INPK_*) */
void inpSaveBindings(void);                                     /* 0x4e4780 (game event 0x1c) */

/* inpdi.c: the DirectInput 8 joysticks (0x49d5c0 / 0x49d7b0 / 0x49b690 / 0x49ba40) */
int diInit(int skipModern);
void diTerm(void);
void diFrame(void);
void diSetting(INPDEV *d, int which, int value);                /* 0x49b910 */
const char *diKeyboardKeyName(int dik);                         /* 0x49c890's DirectInput part (GetObjectInfo) */
const char *diJoyKeyName(INPDEV *d, int key);                   /* 0x49be50 */

/* gmsi.c */
int gmsiCreateAddress(void);                                    /* 'GMSI' 0x4e4c40 */
void gmsiSetMode(int mode);                                     /* 0x4e5750 */
int gmsiTestClick(const float *p);      /* rebuild only (test aid, menutest.c `mclick`): a left click at p */

#endif
