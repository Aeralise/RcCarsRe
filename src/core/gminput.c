/* Input (0x490850 - 0x49e000, the 'GINP' address 0x491280, the race's maps 0x4e3280 / 0x4e4a10 / 0x4e5070): the
 * original reads its devices through DirectInput 8 (C++ classes 0x49b1a0 ...: the manager 0x49b1a0 with up to ten
 * devices, the keyboard 0x49c320, the mouse 0x49cef0, a joystick 0x49b690 per game controller that EnumDevices
 * 0x49d5c0 / 0x49d7b0 finds) into per-key values indexed by the engine's own key codes (the keyboard's table 0x49caf0
 * maps DIK codes to them, Esc = 1, Tab = 0x1f, Enter = 0x39; the joystick's are in src\core\inpjoy.c), and matches
 * them against the bindings of its action maps (0x490c30: 100 actions of up to four bindings, a binding being one
 * key or a combination on a device type, the longer ones first, their keys used up: 0x490e50 / 0x4910e0). Every frame
 * (0x491bf0) the devices read their state (0x49b360) and GINP sends 0x6f with the device manager to the owner of
 * focus slot 0 (the top screen), whose dialog procedure refreshes the menu map 0x1490238 and hands it on as message
 * 0x8c; the player's car refreshes its own map (0x14ab5c8 / 0x14ab5cc) at its 0x6f and copies it into its controls
 * (0x4fc823: car data + 0x574c + 8 * action, the flags and the value).
 *
 * The race's maps (0x4e3280): five layouts - the keyboard's 0x14ab5bc (arrows, Shift, Space, B, R) and 0x14ab5c0
 * (W A S D, Tab, Alt, Z, C), the joystick's 0x14ab5b4 / 0x14ab5b8 / 0x14ab5b0 - and the players' own bindings
 * 0x14ab5a8 / 0x14ab5ac (RCCars.crs Player1 / Player2, 0x4e4a10, starting as copies of the keyboard layouts). At a race
 * (0x4e5070(2)) Input/Player1Layout 0 .. 4 picks a layout, anything else the player's own bindings, into 0x14ab5c8;
 * Input/KbdJoy1 2 (with a Joy1Name) makes the actions 1 .. 8 digital (mode 2); a joystick whose product name is
 * Joy1Name / Joy2Name takes Joy1Sens / Joy1DZone (settings 3 / 4) and stays on, the other joysticks are switched
 * off. In the menus (0x4e5070(1)) every joystick is on again.
 *
 * Rebuilt: the action maps and their match, the menu map (0x491480), the race maps, layouts and the choice, the
 * car's copy, the joystick devices through DirectInput 8 (src\core\inpdi.c) and their arithmetic (inpjoy.c).
 * Interim / not rebuilt: the keyboard comes from the window's key messages (scan codes, which are the DIK codes)
 * instead of DirectInput, and a key pressed and released within one frame still counts as pressed in that frame;
 * the mouse device (gmsi.c reads the mouse itself). The race's hot keys 0x14ab5c4 (Esc, Pause, Space, 1 .. 7, F8 with
 * -dev, F7; the race screen's 0x6f, src\game\racescr.c) are rebuilt; their Esc is unused there (the race screen takes
 * Esc from the menu map, as the original's 0x8c). Player 2's map 0x14ab5cc drives the split screen's second car
 * (racers.c). Modern ([Controls] SplitInput, unless original): in the split screen a player's map reads only the player's own joysticks (pad slot 0 / 1,
 * Joy1Name / Joy2Name); the original matches every joystick that is on against both maps. The binding capture (0x49b3e0 .. 0x49b540) and
 * the bindings' crs records (0x4e4780) serve the Options page "Customize controls" (src\game\menuoptctrl.c).
 * Modern ([Controls] Gamepad, src\modern\gamepad.c): Xbox (XInput), DualShock 4 and DualSense pads are joysticks of
 * their own (taken out of DirectInput's list), always on, the first one player 1's; when the player's map has no
 * joystick binding they get default bindings (GamepadMap); the menus also take the D-pad, B / Circle and Start. */
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gminput.h"
#include "carphys.h"
#include "modern.h"
#include "gamepad.h"
#include "players.h"
#include "luafx.h"
#include "plat.h"

/* @ 0x49caf0  DIK code -> key code (left and right Shift / Ctrl / Alt the same) */
static const unsigned char s_dikToKey[256] = {
    [0x01] = 0x01, [0x02] = 0x12, [0x03] = 0x13, [0x04] = 0x14, [0x05] = 0x15, [0x06] = 0x16, [0x07] = 0x17,
    [0x08] = 0x18, [0x09] = 0x19, [0x0a] = 0x1a, [0x0b] = 0x1b, [0x0c] = 0x1c, [0x0d] = 0x1d, [0x0e] = 0x1e,
    [0x0f] = 0x1f, [0x10] = 0x20, [0x11] = 0x21, [0x12] = 0x22, [0x13] = 0x23, [0x14] = 0x24, [0x15] = 0x25,
    [0x16] = 0x26, [0x17] = 0x27, [0x18] = 0x28, [0x19] = 0x29, [0x1a] = 0x2a, [0x1b] = 0x2b, [0x1c] = 0x39,
    [0x1d] = 0x46, [0x1e] = 0x2e, [0x1f] = 0x2f, [0x20] = 0x30, [0x21] = 0x31, [0x22] = 0x32, [0x23] = 0x33,
    [0x24] = 0x34, [0x25] = 0x35, [0x26] = 0x36, [0x27] = 0x37, [0x28] = 0x38, [0x29] = 0x11, [0x2a] = 0x3a,
    [0x2b] = 0x2c, [0x2c] = 0x3b, [0x2d] = 0x3c, [0x2e] = 0x3d, [0x2f] = 0x3e, [0x30] = 0x3f, [0x31] = 0x40,
    [0x32] = 0x41, [0x33] = 0x42, [0x34] = 0x43, [0x35] = 0x44, [0x36] = 0x3a, [0x37] = 0x67, [0x38] = 0x48,
    [0x39] = 0x49, [0x3a] = 0x2d, [0x3b] = 0x02, [0x3c] = 0x03, [0x3d] = 0x04, [0x3e] = 0x05, [0x3f] = 0x06,
    [0x40] = 0x07, [0x41] = 0x08, [0x42] = 0x09, [0x43] = 0x0a, [0x44] = 0x0b, [0x45] = 0x58, [0x46] = 0x0f,
    [0x47] = 0x5f, [0x48] = 0x60, [0x49] = 0x61, [0x4a] = 0x66, [0x4b] = 0x5c, [0x4c] = 0x5d, [0x4d] = 0x5e,
    [0x4e] = 0x65, [0x4f] = 0x59, [0x50] = 0x5a, [0x51] = 0x5b, [0x52] = 0x62, [0x53] = 0x63, [0x56] = 0x2c,
    [0x57] = 0x0c, [0x58] = 0x0d, [0x9c] = 0x64, [0x9d] = 0x46, [0xb5] = 0x68, [0xb7] = 0x0e, [0xb8] = 0x48,
    [0xc5] = 0x10, [0xc7] = 0x50, [0xc8] = 0x56, [0xc9] = 0x52, [0xcb] = 0x54, [0xcd] = 0x55, [0xcf] = 0x51,
    [0xd0] = 0x57, [0xd1] = 0x53, [0xd2] = 0x4e, [0xd3] = 0x4f, [0xdb] = 0x47, [0xdc] = 0x4b, [0xdd] = 0x4c};

/* a binding as the tables below give it: the action, the device type (K keyboard, J joystick) and the keys */
typedef struct BINDDEF {
    unsigned char action, type, n, key[2];
} BINDDEF;

#define K INPDEV_KEYBOARD
#define J INPDEV_JOYSTICK

/* @ 0x491480  the menu map: the keyboard's bindings, then the joystick's */
static const BINDDEF s_menuBind[] = {
    {INP_LEFT, K, 1, {0x54}}, {INP_RIGHT, K, 1, {0x55}}, {INP_UP, K, 1, {0x56}}, {INP_DOWN, K, 1, {0x57}},
    {INP_HOME, K, 1, {0x50}}, {INP_END, K, 1, {0x51}}, {INP_PGUP, K, 1, {0x52}}, {INP_PGDN, K, 1, {0x53}},
    {INP_TAB, K, 1, {0x1f}}, {INP_SHIFT_TAB, K, 2, {0x3a, 0x1f}}, {INP_ENTER, K, 1, {0x39}}, {INP_ENTER, K, 1, {0x64}},
    {INP_ESC, K, 1, {0x01}}, {INP_SPACE, K, 1, {0x49}}, {INP_BACKSPACE, K, 1, {0x1e}}, {INP_INSERT, K, 1, {0x4e}},
    {INP_DELETE, K, 1, {0x4f}}, {INP_ALT_ENTER, K, 2, {0x48, 0x39}},
    {INP_LEFT, J, 1, {0x17}}, {INP_RIGHT, J, 1, {0x18}}, {INP_UP, J, 1, {0x19}}, {INP_DOWN, J, 1, {0x1a}},
    {INP_TAB, J, 1, {0x20}}, {INP_SHIFT_TAB, J, 1, {0x1f}}, {INP_ENTER, J, 1, {0x01}},
};

/* rebuild only ([Controls] Gamepad): the D-pad (POV 0), B / Circle (button 1) and Start / Options (button 7) */
static const BINDDEF s_menuPadBind[] = {
    {INP_LEFT, J, 1, {0x2b}}, {INP_RIGHT, J, 1, {0x2c}}, {INP_UP, J, 1, {0x2d}}, {INP_DOWN, J, 1, {0x2e}},
    {INP_PAD_B, J, 1, {0x02}}, {INP_ESC, J, 1, {0x08}},
};

/* @ 0x4e3280  the race's layouts: the actions 1 Boost, 2 Left, 3 Right, 4 Forw, 5 Back, 6 Jump, 7 Brake, 8 Reset */
static const BINDDEF s_kbd1[] = {           /* 0x14ab5bc */
    {1, K, 1, {0x3a}}, {2, K, 1, {0x54}}, {3, K, 1, {0x55}}, {4, K, 1, {0x56}}, {5, K, 1, {0x57}},
    {6, K, 1, {0x49}}, {7, K, 1, {0x3f}}, {8, K, 1, {0x23}}, {0}};
static const BINDDEF s_kbd2[] = {           /* 0x14ab5c0 */
    {1, K, 1, {0x1f}}, {2, K, 1, {0x2e}}, {3, K, 1, {0x30}}, {4, K, 1, {0x21}}, {5, K, 1, {0x2f}},
    {6, K, 1, {0x48}}, {7, K, 1, {0x3b}}, {8, K, 1, {0x3d}}, {0}};
static const BINDDEF s_joyA[] = {           /* 0x14ab5b4 */
    {1, J, 1, {4}}, {1, J, 1, {5}}, {2, J, 1, {0x17}}, {3, J, 1, {0x18}}, {4, J, 1, {3}}, {4, J, 1, {8}},
    {5, J, 1, {0x1a}}, {6, J, 1, {1}}, {7, J, 1, {6}}, {7, K, 1, {0x3f}}, {8, J, 1, {7}}, {8, K, 1, {0x23}}, {0}};
static const BINDDEF s_joyB[] = {           /* 0x14ab5b8 */
    {1, J, 1, {1}}, {2, J, 1, {0x17}}, {2, J, 1, {0x2b}}, {3, J, 1, {0x18}}, {3, J, 1, {0x2c}}, {4, J, 1, {0x19}},
    {4, J, 1, {0x2d}}, {5, J, 1, {0x1a}}, {5, J, 1, {0x2e}}, {6, J, 1, {3}}, {7, J, 1, {2}}, {7, K, 1, {0x3f}},
    {8, J, 1, {4}}, {8, K, 1, {0x23}}, {0}};
static const BINDDEF s_joyC[] = {           /* 0x14ab5b0 */
    {1, J, 1, {7}}, {1, J, 1, {8}}, {2, J, 1, {0x17}}, {3, J, 1, {0x18}}, {4, J, 1, {0x19}}, {5, J, 1, {0x1a}},
    {6, J, 1, {1}}, {6, J, 1, {4}}, {7, J, 1, {3}}, {7, K, 1, {0x3f}}, {8, J, 1, {5}}, {8, K, 1, {0x23}}, {0}};

/* rebuild only ([Controls] GamepadMap=default): the pad's bindings when the player's map has no joystick key -
 * X / Square boost, the left stick and the D-pad steer, RT / R2 throttle and LT / L2 back (analogue), A / Cross
 * jump, B / Circle brake, Y / Triangle reset (the pads' buttons in the Xbox order, src\modern\gamepad.c) */
static const BINDDEF s_padDefault[] = {
    {1, J, 1, {3}}, {2, J, 1, {0x17}}, {2, J, 1, {0x2b}}, {3, J, 1, {0x18}}, {3, J, 1, {0x2c}}, {4, J, 1, {0x2a}},
    {5, J, 1, {0x29}}, {6, J, 1, {1}}, {7, J, 1, {2}}, {8, J, 1, {4}}, {0}};

/* @ 0x4e3280 (0x4e446c .. 0x4e4758)  the race's hot keys 0x14ab5c4: keyboard bindings (the binding 0x490850(1) of
 * 0x4e3473, 0x4831f0(key)): 1 Esc, 2 Pause (DIK 0xc5), 3 Space, 4 .. 10 the keys 1 .. 7, 11 F8 (only with -dev,
 * 0x147d544), 12 F7; every action mode 1 (0x490fc0(1) at 0x4e4476) */
static const BINDDEF s_hotKeys[] = {
    {INPK_ESC, K, 1, {0x01}}, {INPK_PAUSE, K, 1, {0x10}}, {INPK_RESUME, K, 1, {0x49}},
    {INPK_MSG1, K, 1, {0x12}}, {INPK_MSG1 + 1, K, 1, {0x13}}, {INPK_MSG1 + 2, K, 1, {0x14}},
    {INPK_MSG1 + 3, K, 1, {0x15}}, {INPK_MSG1 + 4, K, 1, {0x16}}, {INPK_MSG1 + 5, K, 1, {0x17}},
    {INPK_MSG7, K, 1, {0x18}}, {0}};
static const BINDDEF s_hotDev = {INPK_DEVQUIT, K, 1, {0x09}};  /* F8 */
static const BINDDEF s_hotShot = {INPK_SHOT, K, 1, {0x08}};    /* F7 */

#undef K
#undef J

typedef struct MAPSTORE {
    INPUTMAP m;
    INPACTION a[INP_MAP_ACTIONS];   /* 0x490c30: 100 x 0x6c bytes */
} MAPSTORE;

static MAPSTORE s_menu;             /* 0x1490238 */
static MAPSTORE s_layout[5];        /* Player?Layout 0 .. 4: 0x14ab5bc, 0x14ab5c0, 0x14ab5b4, 0x14ab5b8, 0x14ab5b0 */
static MAPSTORE s_own[2];           /* 0x14ab5a8 / 0x14ab5ac: RCCars.crs Player1 / Player2 */
static MAPSTORE s_player[2];        /* 0x14ab5c8 / 0x14ab5cc: the players' maps in a race */
static MAPSTORE s_hot;              /* 0x14ab5c4: the race's hot keys */
static int s_raceMaps;
INPUTMAP *g_inpMap = &s_menu.m;     /* 0x1490238 */

static INPDEV s_kbd;                /* 0x49c320 */
static INPDEV *s_dev[INP_MAXDEV];   /* 0x49b1a0: the manager's list */
static int s_nDev;
static unsigned char s_held[256];   /* by key code */
static unsigned char s_down[256];   /* went down since the last frame */
static int s_inited;

static void mapInit(MAPSTORE *s)
{
    memset(s, 0, sizeof(*s));
    s->m.count = INP_MAP_ACTIONS;
    s->m.act = s->a;
}

/* @ 0x491050  a map copied over another (the same count) */
static void mapCopy(MAPSTORE *to, const MAPSTORE *from)
{
    to->m.count = from->m.count;
    to->m.maxCombo = from->m.maxCombo;
    memcpy(to->a, from->a, sizeof(to->a));
    to->m.act = to->a;
}


static void mapAddDefs(INPUTMAP *m, const BINDDEF *d, int n, INPDEV *dev)
{
    int i, k;
    for (i = 0; i < n && d[i].action; i++) {
        INPBIND b;
        memset(&b, 0, sizeof(b));
        b.count = d[i].n;
        for (k = 0; k < d[i].n; k++)
            b.key[k] = d[i].key[k];
        b.type = d[i].type;
        b.dev = dev;
        if (!inpMapAdd(m, d[i].action, &b))
            logLevel(3, "INP: action %i has four bindings already, key 0x%x left out\n", d[i].action, b.key[0]);
    }
}

/* the devices */
INPDEV *inpDevAdd(int type, int backend, const char *name)
{
    INPDEV *d;
    if (s_nDev >= INP_MAXDEV)                       /* 0x49b2a0 */
        return NULL;
    d = (INPDEV *)calloc(1, sizeof(*d));
    if (!d)
        return NULL;
    d->type = type;
    d->backend = backend;
    d->enabled = 1;                                 /* 0x491480: every device on (+ 0x1c(1)) */
    d->nKeys = type == INPDEV_KEYBOARD ? INP_MAXKEYS : INP_JOYKEYS;
    d->deadZone = 0.1f;                             /* 0x49b690: [0x554638] */
    if (name)
        lstrcpynA(d->name, name, sizeof(d->name));
    s_dev[s_nDev++] = d;
    return d;
}

int inpDevCount(void)
{
    return s_nDev;
}

INPDEV *inpDevGet(int i)
{
    return i >= 0 && i < s_nDev ? s_dev[i] : NULL;
}

/* the device's key flags (vtable + 0x34); the rebuild's keyboard: a key that went down since the last frame */
unsigned inpKeyFlags(const INPDEV *d, int key)
{
    if (d->type == INPDEV_KEYBOARD) {
        /* (interim) "went down" is a key-down message since the last frame (not the keyboard's repeat), as the
         * rebuild's menus always took it; "came up" is 0x49c830's */
        if (key > 0 && key < INP_MAXKEYS && d->down[key])
            return 4;
        return kbdKeyFlags(d, key) & 8;
    }
    return joyKeyFlags(d, key);
}

static unsigned keyFlagsFn(void *dev, int key)
{
    return inpKeyFlags((const INPDEV *)dev, key);
}

/* from the window procedure: WM_KEYDOWN / WM_KEYUP / WM_SYSKEYDOWN / WM_SYSKEYUP */
void inpKeyMessage(UINT msg, WPARAM wp, LPARAM lp)
{
    unsigned dik = (unsigned)(lp >> 16) & 0x7f, key;
    if (lp & 0x1000000)
        dik |= 0x80;                    /* extended keys: the DIK codes 0x80 up */
    /* (the window's messages swap two keys against DirectInput: Pause comes as scan code 0x45 without the extended
     * flag, Num Lock as 0x45 with it; DIK_PAUSE is 0xc5, DIK_NUMLOCK 0x45. The race's Pause key, 0x14ab5c4) */
    if (wp == VK_PAUSE)
        dik = 0xc5;
    else if (wp == VK_NUMLOCK)
        dik = 0x45;
    key = s_dikToKey[dik];
    if (!key)
        return;
    if (msg == WM_KEYDOWN || msg == WM_SYSKEYDOWN) {
        if (!(lp & 0x40000000))         /* not the keyboard's repeat */
            s_down[key] = 1;
        s_held[key] = 1;
    } else
        s_held[key] = 0;
}

static int s_testFocus;             /* (test aids: RCCARSRE_CHATKEYTEST, netadmin.c) */

void inpKeyTestFocus(int on)
{
    s_testFocus = on;
}

/* a DIK code's key held now (the modern features name their keys by DIK code; inpKeyHeld takes the engine's) */
int inpKeyHeldDik(unsigned dik)
{
    return inpKeyHeld(s_dikToKey[dik & 0xff]);
}

/* a key (the engine's key code) held now (the race's keyboard read) */
int inpKeyHeld(int key)
{
    if (key <= 0 || key >= 256 || !s_held[key])
        return 0;
    /* (rebuild only, a consequence of reading window messages instead of DirectInput's device state) a key whose
     * release went to another window stays held here: Shift after Win+Shift+S, Alt after Alt+Tab. A window that
     * is not in the foreground holds nothing, and the modifiers are checked against the keyboard itself. */
    if (g_hWnd && !platIsForeground() && !s_testFocus) {
        memset(s_held, 0, sizeof(s_held));
        return 0;
    }
    if (key == 0x3a || key == 0x46 || key == 0x48) {
        if (!platModHeld(key == 0x3a ? 0 : key == 0x46 ? 1 : 2)) {     /* GetAsyncKeyState (plat_win32.c) */
            s_held[key] = 0;
            return 0;
        }
    }
    return 1;
}

/* @ 0x49c690 (interim: from the key messages)  the keyboard's frame: a key's value 1 while held, and in the frame it
 * went down */
static void kbdFrame(void)
{
    int k;
    memcpy(s_kbd.prev, s_kbd.cur, sizeof(s_kbd.cur));
    for (k = 0; k < INP_MAXKEYS; k++) {
        s_kbd.cur[k] = s_held[k] || s_down[k] ? 1.0f : 0.0f;
        s_kbd.down[k] = s_down[k];
    }
    memset(s_down, 0, sizeof(s_down));
    kbdRestMask(&s_kbd);                /* the keys held since a binding capture's start read 0 */
    for (k = 0; k < INP_MAXKEYS; k++)
        if (s_kbd.cur[k] == 0.0f)
            s_kbd.down[k] = 0;
}

/* @ 0x490e50  a map's actions of this frame from every device that is on: per device its values (at most 0x100),
 * the bindings of the device's type matched, the longest first. strict: the keyboard's keys as the race reads them
 * (inpKeyHeld: nothing while another window has the focus, the modifiers checked) */
static int s_splitOwners;           /* (modern SplitPads) the race is a split screen: the joysticks have owners */
static char s_joyOwner[2][0x100];   /* (modern SplitPads) Input/Joy1Name / Joy2Name at the race's start */
static int s_kbdOwner = -1;         /* (modern SplitPads) the split screen's keyboard owner (0 / 1), -1: both maps read
                                     * it (splitKeyboardOwner) */
static int feedHeld(int key);       /* (test aid RCCARSRE_KEYFEED) */
static int s_kbdOf[2] = {-2, -2};   /* (modern SplitInput) the keyboard of a player: an index, -2 every keyboard,
                                     * -1 none (splitKeyboardDecide) */
static int rawKbHeld(int kb, int key);

/* (modern SplitPads, not in the original) the joystick belongs to the player: a modern pad by its slot (0 player 1,
 * 1 player 2), a DirectInput joystick by its name (Joy1Name / Joy2Name) */
static int joyOwnedBy(const INPDEV *d, int player)
{
    if (d->backend == INPB_XINPUT || d->backend == INPB_HID)
        return d->slot == inpSplitPadSlot(player);
    return s_joyOwner[player][0] && !lstrcmpiA(d->name, s_joyOwner[player]);
}

static void mapUpdateOwned(INPUTMAP *m, int strict, int owner);

static void mapUpdate(INPUTMAP *m, int strict)
{
    mapUpdateOwned(m, strict, -1);
}

/* (owner 0 / 1: the player whose map it is; with SplitPads in the split screen the other joysticks are left out) */
static void mapUpdateOwned(INPUTMAP *m, int strict, int owner)
{
    float values[256];
    int i, n, a;
    if (!m->act)
        return;
    inpMapClear(m);
    if (owner >= 0 && luaFxInputCaptured())
        return;                         /* (modern Lua rc.input.capture: the race's controls get nothing) */
    for (i = 0; i < s_nDev; i++) {
        INPDEV *d = s_dev[i];
        int cnt = d->nKeys;
        if (!d->enabled || !cnt)
            continue;
        if (owner >= 0 && s_splitOwners && d->type == INPDEV_JOYSTICK && !joyOwnedBy(d, owner))
            continue;
        if (owner >= 0 && s_splitOwners && s_kbdOf[owner] == -1 && d->type == INPDEV_KEYBOARD)
            continue;                   /* (modern SplitInput: no keyboard for this player, splitKeyboardDecide) */
        if (cnt > 0x100)
            cnt = 0x100;
        memset(values, 0, sizeof(values));
        memcpy(values, d->cur, (size_t)cnt * sizeof(float));
        if (strict && d->type == INPDEV_KEYBOARD)
            for (n = 0; n < cnt; n++)
                values[n] = owner >= 0 && s_splitOwners && s_kbdOf[owner] >= 0 ? (float)rawKbHeld(s_kbdOf[owner], n)
                            : inpKeyHeld(n) || (owner >= 0 && feedHeld(n)) ? 1.0f : 0.0f;
        if (d->type != INPDEV_KEYBOARD && d->type != INPDEV_MOUSE && d->type != INPDEV_JOYSTICK)
            continue;
        for (n = m->maxCombo; n > 0; n--)
            for (a = 0; a < m->count; a++)
                inpMatchAction(n, &m->act[a], values, d->type, d, keyFlagsFn);
    }
}

/* @ 0x4e4a10  one of the player's bindings from RCCars.crs: 0x2c bytes {valid, then twice {device type, count,
 * keys[3]}}; with valid set the action's bindings are replaced by the two (a device type of 0 skipped) */
static void crsBinding(INPUTMAP *m, const char *player, const char *name, int action)
{
    int rec[11], size = sizeof(rec), b, k;
    memset(rec, 0, sizeof(rec));
    if (!cfgGetBin(player, name, rec, &size) || size != 0x2c || !rec[0])
        return;
    inpMapClearAction(m, action);
    for (b = 0; b < 2; b++) {
        const int *r = &rec[1 + b * 5];
        INPBIND bind;
        if (!r[0])
            continue;
        memset(&bind, 0, sizeof(bind));
        bind.type = r[0];               /* 0x490850(device type) */
        bind.count = r[1] < 0 ? 0 : r[1] > 3 ? 3 : r[1];
        for (k = 0; k < bind.count; k++)
            bind.key[k] = r[2 + k];
        inpMapAdd(m, action, &bind);
    }
}

/* @ 0x4e3280  the race's maps (made once) */
static void raceMapsBuild(void)
{
    static const BINDDEF *const layout[5] = {s_kbd1, s_kbd2, s_joyA, s_joyB, s_joyC};
    static const char *const names[9] = {NULL, "Boost", "Left", "Right", "Forw", "Back", "Jump", "Brake", "Reset"};
    int i, a;
    if (s_raceMaps)
        return;
    s_raceMaps = 1;
    for (i = 0; i < 5; i++) {
        mapInit(&s_layout[i]);
        mapAddDefs(&s_layout[i].m, layout[i], 99, NULL);
    }
    mapInit(&s_player[0]);
    mapInit(&s_player[1]);
    mapCopy(&s_player[0], &s_layout[0]);
    mapCopy(&s_player[1], &s_layout[1]);
    mapCopy(&s_own[0], &s_player[0]);
    mapCopy(&s_own[1], &s_player[1]);
    for (a = 1; a < 9; a++) {
        crsBinding(&s_own[0].m, "Player1", names[a], a);
        crsBinding(&s_own[1].m, "Player2", names[a], a);
    }
    mapInit(&s_hot);                    /* 0x14ab5c4 (0x4e446c): mode 1, then the bindings */
    for (a = 0; a < s_hot.m.count; a++)
        s_hot.a[a].mode = 1;
    mapAddDefs(&s_hot.m, s_hotKeys, 99, NULL);
    if (g_devMode)                      /* (0x4e46db: F8 only with -dev) */
        mapAddDefs(&s_hot.m, &s_hotDev, 1, NULL);
    mapAddDefs(&s_hot.m, &s_hotShot, 1, NULL);
}

static int cfgIntDef(const char *section, const char *name, int def)
{
    int v = def;
    if (!cfgGetInt(section, name, &v))
        v = def;
    return v;
}

static int mapHasType(const INPUTMAP *m, int type)
{
    int a, k;
    for (a = 0; a < m->count; a++)
        for (k = 0; k < 4; k++)
            if (m->act[a].bind[k].count && m->act[a].bind[k].type == type)
                return 1;
    return 0;
}

static void logMap(int player, const char *what, const INPUTMAP *m)
{
    static const char *const names[9] = {"", "Boost", "Left", "Right", "Forw", "Back", "Jump", "Brake", "Reset"};
    char line[512];
    int a, k, len;
    for (a = 1; a < 9; a++) {
        len = wsprintfA(line, "INP: player %i %s %-5s mode %i:", player + 1, what, names[a], m->act[a].mode);
        for (k = 0; k < 4; k++) {
            const INPBIND *b = &m->act[a].bind[k];
            if (!b->count)
                continue;
            len += wsprintfA(line + len, " %s 0x%x%s", b->type == INPDEV_KEYBOARD ? "key" : b->type == INPDEV_JOYSTICK ?
                             "joy" : "mouse", b->key[0], b->dev ? "(pad)" : "");
        }
        logLevel(5, "%s\n", line);
    }
}

/* the modern pads' dead zone: GamepadDeadzone, else the original's setting (Input/Joy1DZone through 0x49b910) */
static void padDeadZone(void)
{
    float dz;
    if (!g_modern.gamepad)
        return;
    if (g_modern.gamepadDeadzone >= 0.0f)
        dz = g_modern.gamepadDeadzone;
    else
        dz = (float)joyDeadZoneDI(cfgIntDef("Input", "Joy1DZone", 50), &dz) / 10000.0f;
    padSetDeadZone(dz);
}

/* (modern [Controls] SplitInput, not in the original; the user's reports and wishes 2026-11-15) In the split screen
 * the original gives each player's race map its own keyboard layout (Player1Layout 0: arrows, Shift boost, Space
 * jump, B brake, R reset; Player2Layout 1: W A S D, Tab boost, Alt jump, Z brake, C reset; 0x4e3280) and lets both
 * maps read the whole keyboard and every joystick (0x490e50 matches every enabled device): no key is in both layouts,
 * but a W A S D player who presses Space / Shift / R / B moves the other car, every action alike. The rebuild:
 *  - kbpad (the default): player 1 = the keyboard (player 1's own layout or bindings, every key) + the mouse camera,
 *    and a second pad (slot 1); player 2 = the first pad (slot 0) and no key;
 *  - padpad: pad slot 0 player 1, slot 1 player 2; the keyboard to the player who drives with it (the device of each
 *    player's last race actions, 10 s; before any input: the player without a pad of its own when exactly one has
 *    one; that player's map also has the other layout's keys), both maps when both do;
 *  - with two keyboards (either mode): keyboard 1 drives player 1, keyboard 2 player 2, each with the player 1 style
 *    layout (arrows, Shift, Space, B, R) unless the player's layout is the RCCars.crs bindings; pads then slot 0
 *    player 1, slot 1 player 2. The keyboards are told apart by Raw Input (WM_INPUT, RIM_TYPEKEYBOARD, the event's
 *    hDevice) and numbered by their first key press since the game started (so the keyboard that drove the menus is
 *    keyboard 1); one that is unplugged (no longer in GetRawInputDeviceList, checked every 2 s) leaves the list and
 *    the rest move up. Devices that never pressed a key (the virtual keyboards Windows lists) do not count;
 *  - original (a hidden compatibility value): the original's shared maps.
 * The menus read every keyboard as before; one-player races are unchanged.
 * Test aids (rebuild only, default off): RCCARSRE_KBDOWNER=<1|2> makes that player the keyboard's owner (padpad);
 * RCCARSRE_KEYFEED=<key>,<key>,... (engine key codes in hex, e.g. 49 Space, 3a Shift, 48 Alt, 1f Tab) holds those
 * keys on keyboard 1 from the race's start on, RCCARSRE_KEYFEED2 on keyboard 2 (it then counts as a second keyboard),
 * and every second the actions fired in each player's map are logged ("INP: keyfeed"). */
static int s_feedInit, s_nFeed, s_feed[2][16], s_nFeedK[2];

static void feedParse(void)
{
    int k;
    s_feedInit = 1;
    for (k = 0; k < 2; k++) {
        const char *e = getenv(k ? "RCCARSRE_KEYFEED2" : "RCCARSRE_KEYFEED");
        while (e && *e && s_nFeedK[k] < 16) {
            char *end;
            long v = strtol(e, &end, 16);
            if (end == e)
                break;
            if (v > 0 && v < 256)
                s_feed[k][s_nFeedK[k]++] = (int)v;
            e = *end == ',' ? end + 1 : end;
        }
        if (s_nFeedK[k])
            logMsg("INP: test aid RCCARSRE_KEYFEED%s: %i key(s) held in the race on keyboard %i", k ? "2" : "",
                   s_nFeedK[k], k + 1);
    }
    s_nFeed = s_nFeedK[0] + s_nFeedK[1];
}

/* a fed key of keyboard kb (0 / 1; -2: either) */
static int feedHeldKb(int kb, int key)
{
    int i, k;
    if (!s_feedInit)
        feedParse();
    if (!s_nFeed || !s_raceMaps || !(g_gameFlags & 0x20))
        return 0;
    for (k = 0; k < 2; k++)
        if (kb == -2 || kb == k)
            for (i = 0; i < s_nFeedK[k]; i++)
                if (s_feed[k][i] == key)
                    return 1;
    return 0;
}

static int feedHeld(int key)
{
    return feedHeldKb(-2, key);
}

/* ---- the keyboards by Raw Input (modern SplitInput) ---- */
#define RAWKB_MAX 4
typedef struct RAWKB {
    HANDLE h;                       /* the device (RAWINPUTHEADER.hDevice); (HANDLE)1: the test aid's keyboard 2 */
    unsigned char held[256];        /* by the engine's key code */
} RAWKB;
static RAWKB s_rkb[RAWKB_MAX];
static int s_nRkb, s_rkbRegistered;
static int s_mapUse[2];             /* 0 the player's map, 1 + the other layout's keys (s_merged), 2 the player 1
                                     * style layout (s_p1style) */
static MAPSTORE s_merged[2], s_p1style[2];
static int s_forceOwner = -1;       /* RCCARSRE_KBDOWNER */
static int s_padAtStart[2], s_ownLayout[2];

static void rawKbRegister(void)
{
#ifdef _WIN32
    RAWINPUTDEVICE d;
    if (s_rkbRegistered || !g_hWnd)
        return;
    d.usUsagePage = 1;
    d.usUsage = 6;                  /* keyboard; no RIDEV_NOLEGACY: the key messages stay (the menus, the chat) */
    d.dwFlags = 0;
    d.hwndTarget = g_hWnd;
    s_rkbRegistered = RegisterRawInputDevices(&d, 1, sizeof(d)) ? 1 : -1;
    logLevel(5, "INP: raw keyboard input %s\n", s_rkbRegistered > 0 ? "registered" : "could not be registered");
#else
    if (!s_rkbRegistered)           /* (Linux: SDL's keyboard ids, plat_sdl.c -> inpKeyboardEvent) */
        logLevel(5, "INP: keyboards told apart by SDL's keyboard ids\n");
    s_rkbRegistered = 1;
#endif
}

static int rawKbIndex(HANDLE h, int add)
{
    int i;
    for (i = 0; i < s_nRkb; i++)
        if (s_rkb[i].h == h)
            return i;
    if (!add || s_nRkb >= RAWKB_MAX)
        return -1;
    memset(&s_rkb[s_nRkb], 0, sizeof(RAWKB));
    s_rkb[s_nRkb].h = h;
    logMsg("INP: keyboard %i: first key press (device 0x%p)", s_nRkb + 1, h);
    return s_nRkb++;
}

/* a key event of one keyboard: the raw input's below, or (Linux) SDL's key event with its keyboard id */
void inpKeyboardEvent(void *dev, unsigned dik, int down)
{
    unsigned key = s_dikToKey[dik & 0xff];
    int k = rawKbIndex((HANDLE)dev, down);
    if (k < 0 || !key)
        return;
    s_rkb[k].held[key] = (unsigned char)down;
}

/* WM_INPUT (gmwin.c): a key event of one keyboard */
void inpRawInput(LPARAM lp)
{
#ifdef _WIN32
    RAWINPUT ri;
    UINT size = sizeof(ri);
    unsigned dik;
    if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) == (UINT)-1 ||
        ri.header.dwType != RIM_TYPEKEYBOARD || !ri.header.hDevice)
        return;
    if ((ri.data.keyboard.Flags & RI_KEY_E0) && ri.data.keyboard.MakeCode == 0x2a)
        return;                     /* (the fake Shift of the extended keys) */
    dik = (ri.data.keyboard.MakeCode & 0x7f) | (ri.data.keyboard.Flags & RI_KEY_E0 ? 0x80u : 0u);
    inpKeyboardEvent(ri.header.hDevice, dik, !(ri.data.keyboard.Flags & RI_KEY_BREAK));
#else
    (void)lp;
#endif
}

/* every 2 s: a keyboard that is gone leaves the list (the others move up) */
static void rawKbPrune(void)
{
#ifdef _WIN32
    static DWORD last;
    RAWINPUTDEVICELIST list[64];
    UINT n = 64, i;
    int k, j, found;
    DWORD now = platTickCount();
    if (now - last < 2000)
        return;
    last = now;
    if (GetRawInputDeviceList(list, &n, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1)
        return;
    for (k = 0; k < s_nRkb;) {
        found = s_rkb[k].h == (HANDLE)1;
        for (i = 0; i < n && !found; i++)
            found = list[i].hDevice == s_rkb[k].h;
        if (found) {
            k++;
            continue;
        }
        logMsg("INP: keyboard %i was removed", k + 1);
        for (j = k; j + 1 < s_nRkb; j++)
            s_rkb[j] = s_rkb[j + 1];
        s_nRkb--;
    }
#endif                              /* (interim on Linux: an unplugged keyboard stays in the list) */
}

/* a key of keyboard kb held (the race's read: nothing while another window is in front) */
static int rawKbHeld(int kb, int key)
{
    if (feedHeldKb(kb, key))
        return 1;
    if (kb < 0 || kb >= s_nRkb || key <= 0 || key >= 256 || (g_hWnd && !platIsForeground()))
        return 0;
    return s_rkb[kb].held[key] != 0;
}

/* the keyboards that count (pressed a key; the test aid's second keyboard too) */
static int rawKbCount(void)
{
    if (!s_feedInit)
        feedParse();
    if (s_nFeedK[1] && rawKbIndex((HANDLE)1, 0) < 0) {
        if (s_nRkb == 0)
            rawKbIndex((HANDLE)2, 1);   /* (the test aid: keyboard 1 stands for the real one) */
        rawKbIndex((HANDLE)1, 1);
    }
    return s_nRkb;
}

int inpSplitKeyboards(void)
{
    return s_splitOwners ? rawKbCount() : 0;
}

/* the pad slot of a player in the split screen (modern.c modernPadSlot) */
int inpSplitPadSlot(int player)
{
    int mode = gsGetMode();
    if (mode != 9 && mode != 10 && player == 0 && g_modern.gamepad)
        return padActiveSlot();     /* (modern: one player - the pad used last is player 1's: its rumble, light bar) */
    if ((mode != 9 && mode != 10) || g_modern.splitInput != SPLITIN_KBPAD || (player != 0 && player != 1))
        return player;
    return inpSplitKeyboards() >= 2 ? player : 1 - player;
}

/* the split screen's device line for the set-up screen (menumulti.c) */
void inpSplitDescribe(char *out, int size)
{
    int k = rawKbCount(), p0 = g_modern.gamepad && padConnected(0), p1 = g_modern.gamepad && padConnected(1);
    if (g_modern.splitInput == SPLITIN_ORIGINAL)
        _snprintf(out, size, "Player 1 and 2: every keyboard and controller (original)");
    else if (k >= 2)
        _snprintf(out, size, "Player 1: keyboard 1 + mouse%s     Player 2: keyboard 2%s", p0 ? " + controller 1" : "",
                  p1 ? " + controller 2" : "");
    else if (g_modern.splitInput == SPLITIN_KBPAD)
        _snprintf(out, size, "Player 1: keyboard + mouse%s     Player 2: %s", p1 ? " + controller 2" : "",
                  p0 ? "controller 1" : "connect a controller");
    else
        _snprintf(out, size, "Player 1: controller 1%s     Player 2: controller 2%s     (keyboard: whoever uses it)",
                  p0 ? "" : " (not connected)", p1 ? "" : " (not connected)");
    out[size - 1] = 0;
}

/* at the race's start (inpSetMode 2): the maps the split screen may use */
static void splitKeyboardOwner(void)
{
    const char *force = getenv("RCCARSRE_KBDOWNER");
    int p, a, k;
    s_forceOwner = -1;
    s_kbdOf[0] = s_kbdOf[1] = -2;
    s_mapUse[0] = s_mapUse[1] = 0;
    if (!s_splitOwners)
        return;
    rawKbRegister();
    for (p = 0; p < 2; p++) {
        int other = 1 - p;
        s_padAtStart[p] = g_modern.gamepad && padConnected(p);
        mapCopy(&s_merged[p], &s_player[p]);
        mapCopy(&s_p1style[p], &s_player[p]);
        for (a = 1; a < 9; a++)
            for (k = 0; k < 4; k++) {
                INPBIND bd = s_player[other].m.act[a].bind[k];
                if (!bd.count || bd.type != INPDEV_KEYBOARD)
                    continue;
                if (!inpMapAdd(&s_merged[p].m, a, &bd))
                    logLevel(5, "INP: split screen: player %i's action %i has no room for player %i's key 0x%x\n",
                             p + 1, a, other + 1, bd.key[0]);
            }
        if (s_ownLayout[p] == 1) {      /* the W A S D layout: on a keyboard of its own the player 1 style keys */
            for (a = 1; a < 9; a++)
                for (k = 0; k < 4; k++)
                    if (s_p1style[p].m.act[a].bind[k].type == INPDEV_KEYBOARD)
                        s_p1style[p].m.act[a].bind[k].count = 0;
            mapAddDefs(&s_p1style[p].m, s_kbd1, 99, NULL);
        }
    }
    if (force && (*force == '1' || *force == '2')) {
        s_forceOwner = *force - '1';
        logMsg("INP: test aid RCCARSRE_KBDOWNER: player %i owns the keyboard", s_forceOwner + 1);
    }
    logLevel(5, "INP: split screen: SplitInput %i, pads at the start: player 1 %i, player 2 %i, keyboards %i\n",
             g_modern.splitInput, s_padAtStart[0], s_padAtStart[1], rawKbCount());
}

/* once a frame (inpPlayerControls of player 0's car first): who reads which keyboard */
static void splitKeyboardDecide(void)
{
    int k0, k1, owner = -1, kb[2], use[2] = {0, 0};
    static int logged[4] = {-9, -9, -9, -9};
    if (!s_splitOwners)
        return;
    rawKbPrune();
    if (rawKbCount() >= 2) {            /* a keyboard each, the player 1 style keys */
        kb[0] = 0, kb[1] = 1;
        use[0] = s_ownLayout[0] == 1 ? 2 : 0;
        use[1] = s_ownLayout[1] == 1 ? 2 : 0;
    } else if (g_modern.splitInput == SPLITIN_KBPAD) {
        kb[0] = s_forceOwner == 1 ? -1 : -2;
        kb[1] = s_forceOwner == 1 ? -2 : -1;
    } else {                            /* padpad: whoever drives with the keyboard */
        if (s_forceOwner >= 0)
            owner = s_forceOwner;
        else {
            k0 = inpRecentDevice(0, 10000) == INPDEV_KEYBOARD;
            k1 = inpRecentDevice(1, 10000) == INPDEV_KEYBOARD;
            if (k0 != k1)
                owner = k0 ? 0 : 1;
            else if (!k0 && !k1 && s_padAtStart[0] != s_padAtStart[1])
                owner = s_padAtStart[0] ? 1 : 0;
        }
        kb[0] = owner == 1 ? -1 : -2;
        kb[1] = owner == 0 ? -1 : -2;
        if (owner >= 0)
            use[owner] = 1;
    }
    if (kb[0] != logged[0] || kb[1] != logged[1] || use[0] != logged[2] || use[1] != logged[3]) {
        static const char *const useName[3] = {"its own keys", "both layouts' keys", "the player 1 style keys"};
        int p;
        for (p = 0; p < 2; p++)
            logMsg("INP: split screen: player %i reads %s%s%s", p + 1,
                   kb[p] == -1 ? "no keyboard" : kb[p] == -2 ? "every keyboard" : kb[p] == 0 ? "keyboard 1" :
                   "keyboard 2", kb[p] == -1 ? "" : ", ", kb[p] == -1 ? "" : useName[use[p]]);
        logged[0] = kb[0], logged[1] = kb[1], logged[2] = use[0], logged[3] = use[1];
    }
    s_kbdOf[0] = kb[0], s_kbdOf[1] = kb[1];
    s_mapUse[0] = use[0], s_mapUse[1] = use[1];
    s_kbdOwner = owner;
}


/* the actions fired in the players' maps, once a second while RCCARSRE_KEYFEED holds keys */
static void feedLog(int player, const INPUTMAP *m)
{
    static DWORD last[2];
    static const char *const names[9] = {"", "Boost", "Left", "Right", "Forw", "Back", "Jump", "Brake", "Reset"};
    char line[256];
    int a, len;
    DWORD now = platTickCount();
    if (!s_nFeed || now - last[player] < 1000)
        return;
    last[player] = now;
    len = wsprintfA(line, "INP: keyfeed: player %i fires:", player + 1);
    for (a = 1; a < 9 && a < m->count; a++)
        if (m->act[a].flags & 1)
            len += wsprintfA(line + len, " %s", names[a]);
    logMsg("%s", line);
}

/* @ 0x4e5070 (the input part; gmsi.c's 0x4e5750 runs first)  1: the menus - the keyboard and the joysticks on;
 * 2: a race - the players' maps from their layouts, the joysticks by name */
void inpSetMode(int mode)
{
    static const char *const kbdJoy[2] = {"KbdJoy1", "KbdJoy2"}, *const layoutKey[2] = {"Player1Layout",
                                                                                         "Player2Layout"};
    static const char *const joyName[2] = {"Joy1Name", "Joy2Name"}, *const sensKey[2] = {"Joy1Sens", "Joy2Sens"},
                             *const dzKey[2] = {"Joy1DZone", "Joy2DZone"};
    char name[2][0x100];
    int i, p;
    if (!s_inited)
        return;
    if (mode == 1) {
        for (i = 0; i < s_nDev; i++)
            s_dev[i]->enabled = s_dev[i]->type != INPDEV_MOUSE;    /* (the mouse device is not rebuilt) */
        padSetMode(0);
        padDeadZone();
        return;
    }
    if (mode != 2)
        return;
    raceMapsBuild();
    s_splitOwners = g_modern.splitPads && (gsGetMode() == 9 || gsGetMode() == 10);
    for (p = 0; p < 2; p++) {
        /* the defaults 0x4e3280 registers: KbdJoy1 / KbdJoy2 1, Player1Layout 0, Player2Layout 1 */
        int joy = cfgIntDef("Input", kbdJoy[p], 1), layout = cfgIntDef("Input", layoutKey[p], p), a, joyRaw = joy;
        name[p][0] = 0;
        if (joy && (!cfgGetStr("Input", joyName[p], name[p], sizeof(name[p])) || !name[p][0]))
            joy = 0;
        mapCopy(&s_player[p], layout >= 0 && layout <= 4 ? &s_layout[layout] : &s_own[p]);
        s_ownLayout[p] = layout >= 0 && layout <= 4 ? layout : -1;   /* (modern SplitInput) */
        for (a = 1; a < 9; a++)             /* 0x490f90: KbdJoy 2 digital, else analogue */
            s_player[p].a[a].mode = joy != 2 ? 0 : 2;
        if (g_modern.gamepad && g_modern.gamepadMap && !mapHasType(&s_player[p].m, INPDEV_JOYSTICK)) {
            /* (modern) the player's pad gets the default bindings */
            /* (outside the split screen every pad drives player 1 - dev NULL: any joystick device -, so a second
             * pad, e.g. a DualShock 4 in slot 1 with a DualSense in slot 0, steers too; user report 2026-11-15:
             * the DS4's sticks and triggers did nothing in a race) */
            mapAddDefs(&s_player[p].m, s_padDefault, 99, gsGetMode() == 9 || gsGetMode() == 10 ?
                       padDevice(modernPadSlot(p)) : NULL);
            for (a = 1; a < 9; a++)
                s_player[p].a[a].mode = joy != 2 ? 0 : 2;
        }
        lstrcpynA(s_joyOwner[p], name[p], sizeof(s_joyOwner[p]));
        if (p == 1 && (gsGetMode() == 9 || gsGetMode() == 10)) {     /* (rebuild only: the log) */
            logLevel(5, "INP: race: Player2Layout %i (%s), KbdJoy2 %i (%i with Joy2Name '%s')%s; SplitPads %i\n",
                     layout, layout >= 0 && layout <= 4 ? "a layout" : "the RCCars.crs bindings", joyRaw, joy,
                     name[p], g_modern.gamepad && g_modern.gamepadMap ? ", the pad's defaults when no joystick key" :
                     "", g_modern.splitPads);
            logMap(p, "race", &s_player[p].m);
        }
        if (p == 0) {
            logLevel(5, "INP: race: Player1Layout %i (%s), KbdJoy1 %i (%i with Joy1Name '%s')%s\n", layout,
                     layout >= 0 && layout <= 4 ? "a layout" : "the RCCars.crs bindings", joyRaw, joy, name[p],
                     g_modern.gamepad && g_modern.gamepadMap ? ", the pad's defaults when no joystick key" : "");
            logMap(p, "race", &s_player[p].m);
        }
    }
    splitKeyboardOwner();
    for (i = 0; i < s_nDev; i++) {
        INPDEV *d = s_dev[i];
        if (d->type == INPDEV_KEYBOARD)
            d->enabled = 1;
        else if (d->type == INPDEV_MOUSE)
            d->enabled = 0;                 /* (+ the setting 3 = 0x50) */
        else if (d->backend == INPB_XINPUT || d->backend == INPB_HID)
            d->enabled = 1;                 /* (modern) the pads stay on */
        else {
            d->enabled = 0;
            for (p = 0; p < 2; p++)
                if (name[p][0] && !lstrcmpiA(d->name, name[p])) {
                    diSetting(d, 3, cfgIntDef("Input", sensKey[p], 50));
                    diSetting(d, 4, cfgIntDef("Input", dzKey[p], 50));
                    d->enabled = 1;
                    break;
                }
        }
    }
    padSetMode(1);
    padDeadZone();
}

/* @ 0x4fc823 (the car's '$CAR' 0x6f, while its controller's state is 1 and the car's type 0)  the player's map
 * (0x14ab5c8 for the car of focus slot 4, 0x14ab5cc for slot 5) refreshed (0x490e50) and its actions 0 .. 9 copied:
 * flag 1 when fired, 8 for the map's bit 2, 2 for bit 3 (digital), 4 for bit 1 (analogue); the value */
static void noteDevice(int player, const INPUTMAP *m);

void inpPlayerControls(int player, CARCTRL *ctrl)
{
    INPUTMAP *m;
    int a;
    if (!s_raceMaps)
        inpSetMode(2);
    if ((player & 1) == 0)
        splitKeyboardDecide();          /* (modern SplitPads: the keyboard's owner in the split screen) */
    m = !s_splitOwners || !s_mapUse[player & 1] ? &s_player[player & 1].m :
        s_mapUse[player & 1] == 1 ? &s_merged[player & 1].m : &s_p1style[player & 1].m;
    memset(ctrl, 0, 10 * sizeof(CARCTRL));
    if (!m->act)
        return;
    mapUpdateOwned(m, 1, player & 1);   /* (modern SplitPads: in the split screen only the player's joysticks) */
    for (a = 0; a < 10; a++) {
        unsigned f = a < m->count ? m->act[a].flags : 0;
        ctrl[a].flags = f & 1 ? 1u : 0u;
        if (f & 4)
            ctrl[a].flags |= 8;
        if (f & 8)
            ctrl[a].flags |= 2;
        if (f & 2)
            ctrl[a].flags |= 4;
        ctrl[a].value = m->act[a].value;
    }
    noteDevice(player & 1, m);
    feedLog(player & 1, m);
}

/* (modern MouseCamera, src\modern\padcam.c) the device that produced a player's race actions last: a held action
 * whose keyboard binding has all its keys held is the keyboard's, any other held action a joystick's (the pad's) */
static DWORD s_lastKbd[2], s_lastPad[2];

static void noteDevice(int player, const INPUTMAP *m)
{
    int a, k, i, kb, held = 0;
    DWORD now = platTickCount();
    for (a = 0; a < 10 && a < m->count; a++) {
        const INPACTION *act = &m->act[a];
        if (!(act->flags & 1))
            continue;
        kb = 0;
        for (k = 0; k < 4 && !kb; k++) {
            const INPBIND *b = &act->bind[k];
            int all = b->count > 0 && b->type == INPDEV_KEYBOARD;
            for (i = 0; all && i < b->count && i < 3; i++)
                if (!inpKeyHeld(b->key[i]))
                    all = 0;
            kb = all;
        }
        held |= kb ? 1 : 2;
    }
    if ((held & 3) == 1)                /* (a frame with a pad action counts as the pad's: a pad player is not taken
                                         * for a keyboard player by a key of the other player that its map reads) */
        s_lastKbd[player] = now ? now : 1;
    if (held & 2)
        s_lastPad[player] = now ? now : 1;
}

int inpRecentDevice(int player, unsigned withinMs)
{
    DWORD now = platTickCount(), k, p;
    int kOk, pOk;
    if (player < 0 || player > 1)
        return 0;
    k = s_lastKbd[player], p = s_lastPad[player];
    kOk = k && now - k <= withinMs;
    pOk = p && now - p <= withinMs;
    if (kOk && (!pOk || (int)(k - p) >= 0))
        return INPDEV_KEYBOARD;
    return pOk ? INPDEV_JOYSTICK : 0;
}

/* 1 when the player's race map has a keyboard binding */
int inpMapHasKeyboard(int player)
{
    const INPUTMAP *m;
    int a, k;
    if (!s_raceMaps || player < 0 || player > 1)
        return 0;
    m = &s_player[player].m;
    for (a = 0; m->act && a < m->count && a < 10; a++)
        for (k = 0; k < 4; k++)
            if (m->act[a].bind[k].count && m->act[a].bind[k].type == INPDEV_KEYBOARD)
                return 1;
    return 0;
}

/* 0x4f3220's Input/Joy1Sens (the car of 0x4870c0(0)) / Joy2Sens (0x4870c0(1)) */
int inpJoySens(int player)
{
    return cfgIntDef("Input", player ? "Joy2Sens" : "Joy1Sens", 50);
}

/* 0x4c81a0's test for the Controls sliders: Input/KbdJoy1 and a Joy1Name; (modern) or the player's pad */
int inpJoystickReady(int player)
{
    char name[0x100];
    name[0] = 0;
    cfgGetStr("Input", player ? "Joy2Name" : "Joy1Name", name, sizeof(name));
    if (cfgIntDef("Input", player ? "KbdJoy2" : "KbdJoy1", 1) && name[0])
        return 1;
    return g_modern.gamepad && padConnected(modernPadSlot(player));
}

/* (modern, PadCamera, src\modern\padcam.c) what of the player's pad the race map leaves free: bit 0 the right stick
 * (no joystick binding of the keys Rx- / Rx+ 0x27 / 0x28, Ry- / Ry+ 0x25 / 0x26, see joyFrame), bit 1 its click R3
 * (button 10, the key 10). A binding of any joystick (dev NULL) counts as the pad's too. 0 before the race maps. */
int inpPadCameraFree(int player)
{
    const INPUTMAP *m;
    INPDEV *pad = padDevice(modernPadSlot(player));
    int a, k, i, free = 3;
    if (!s_raceMaps || player < 0 || player > 1)
        return 0;
    m = &s_player[player].m;
    for (a = 0; m->act && a < m->count; a++)
        for (k = 0; k < 4; k++) {
            const INPBIND *b = &m->act[a].bind[k];
            if (!b->count || b->type != INPDEV_JOYSTICK || (b->dev && b->dev != pad))
                continue;
            for (i = 0; i < b->count && i < 3; i++) {
                if (b->key[i] >= 0x25 && b->key[i] <= 0x28)
                    free &= ~1;
                if (b->key[i] == 10)
                    free &= ~2;
            }
        }
    return free;
}

/* rebuild only (the developer mode's V key, src\modern\devmode.c): 1 when a keyboard binding of the player's race map
 * uses the key of the DirectInput scan code dik */
int inpKeyboardDikBound(int player, unsigned dik)
{
    const INPUTMAP *m;
    int a, k, i, key = dik < 256 ? s_dikToKey[dik] : 0;
    if (!key || !s_raceMaps || player < 0 || player > 1)
        return 0;
    m = &s_player[player].m;
    for (a = 0; m->act && a < m->count; a++)
        for (k = 0; k < 4; k++) {
            const INPBIND *b = &m->act[a].bind[k];
            if (!b->count || b->type != INPDEV_KEYBOARD)
                continue;
            for (i = 0; i < b->count && i < 3; i++)
                if (b->key[i] == key)
                    return 1;
        }
    return 0;
}

/* the binding capture (the device manager 0x49b1a0: + 0x38 on, + 0x3c / + 0x40 the cancel key's device and key) */
static int s_capturing;
static INPDEV *s_capEscDev;
static int s_capEscKey;

/* @ 0x49b3e0  every device's rest capture (vtable + 0x30: the keyboard 0x49caa0, a joystick 0x49c2b0) */
void inpRestCapture(void)
{
    int i;
    for (i = 0; i < s_nDev; i++) {
        if (s_dev[i]->type == INPDEV_KEYBOARD)
            kbdRestCapture(s_dev[i]);
        else if (s_dev[i]->type == INPDEV_JOYSTICK)
            joyRestCapture(s_dev[i]);
    }
}

/* @ 0x49b3d0  the manager's keyboard */
INPDEV *inpKeyboard(void)
{
    return s_inited ? &s_kbd : NULL;
}

/* @ 0x49b410  the capture starts: the devices' keys now at rest, the keyboard's escKey alone cancels */
void inpCaptureStart(int escKey)
{
    inpRestCapture();
    s_capEscDev = inpKeyboard();
    s_capturing = 1;
    s_capEscKey = escKey;
}

/* @ 0x49b430 */
void inpCaptureStop(void)
{
    s_capturing = 0;
    inpRestCapture();
}

/* @ 0x49b440  the capture's frame: the first device that is on with an analogue key over 0.5, or a key that came up
 * (vtable + 0x34 flags 2 / 8, keys from 1), gives the binding (0x49b540: that key and every key still over 0.5, at
 * most *count) and ends the capture (1); 0 while nothing came; not capturing: no keys and 1 */
int inpCapture(INPDEV **dev, int *count, int *keys)
{
    int i, k;
    if (!s_capturing) {
        *count = 0;
        return 1;
    }
    for (i = 0; i < s_nDev; i++) {
        INPDEV *d = s_dev[i];
        if (!d->enabled)                            /* 0x49b660 */
            continue;
        for (k = 1; k < d->nKeys; k++) {
            unsigned f = inpKeyFlags(d, k);
            int first;
            if (f & 2) {
                if (!(d->cur[k] > 0.5f))
                    continue;
                first = 0;
            } else if (f & 8)
                first = k;
            else
                continue;
            *dev = d;
            inpCollectKeys(d, d->cur, d->nKeys, count, keys, first, s_capEscDev, s_capEscKey);
            s_capturing = 0;
            return 1;
        }
    }
    return 0;
}

/* a device's key name (vtable + 0x38): the keyboard 0x49c890 (F1 .. F12, Shift / Ctrl / Alt - the rebuild's keyboard
 * has no left / right keys, 0x49c4a0's settings 4 .. 6 off - else the DirectInput name of the first DIK code of the
 * key, table 0x49caf0), a joystick 0x49be50 */
static const char *keyName(INPDEV *d, int key)
{
    static char s_f[8];
    int dik;
    if (d->type == INPDEV_JOYSTICK)
        return diJoyKeyName(d, key);
    if (d->type != INPDEV_KEYBOARD)
        return "";
    if (key >= 2 && key <= 0xd) {
        wsprintfA(s_f, "F%d", key - 1);
        return s_f;
    }
    if (key == 0x3a || key == 0x45)
        return "Shift";
    if (key == 0x46 || key == 0x4d)
        return "Ctrl";
    if (key == 0x48 || key == 0x4a)
        return "Alt";
    for (dik = 0; dik < 0x100; dik++)
        if (s_dikToKey[dik] == key)
            return diKeyboardKeyName(dik);
    return "";
}

/* 0x490900(0x1490234, '+') */
const char *inpBindName(const INPBIND *b)
{
    return inpBindText(b, inpKeyboard(), '+', keyName);
}

INPUTMAP *inpRaceMap(int player)
{
    raceMapsBuild();
    return &s_player[player & 1].m;
}

INPUTMAP *inpOwnMap(int player)
{
    raceMapsBuild();
    return &s_own[player & 1].m;
}

INPUTMAP *inpLayoutMap(int layout)
{
    raceMapsBuild();
    return layout >= 0 && layout <= 4 ? &s_layout[layout].m : NULL;
}

/* @ 0x4c8d71  the race screen's 0x6f: 0x14ab5c4->0x490e50(the device manager) - every device that is on matched
 * (only the keyboard has bindings here); the keys as the menus read them (a press: a key-down message since the
 * last frame, interim as everywhere) */
INPUTMAP *inpRaceKeys(void)
{
    raceMapsBuild();
    if (!s_inited) {
        inpMapClear(&s_hot.m);
        return &s_hot.m;
    }
    mapUpdate(&s_hot.m, 0);
    return &s_hot.m;
}

/* @ 0x4e4b90  one of the player's bindings into RCCars.crs: 0x2c bytes {1, then the action's bindings 0 and 1 as
 * {device type, count, keys[3]} (zeros for a free one; only the binding's keys copied)} */
static void crsSaveBinding(INPUTMAP *m, const char *player, const char *name, int action)
{
    int rec[11], b, k;
    memset(rec, 0, sizeof(rec));
    rec[0] = 1;
    for (b = 0; b < 2; b++) {
        const INPBIND *bind = inpMapBind(m, action, b);
        if (!bind)
            continue;
        rec[1 + b * 5] = bind->type;
        rec[2 + b * 5] = bind->count;
        for (k = 0; k < bind->count && k < 3; k++)
            rec[3 + b * 5 + k] = bind->key[k];
    }
    cfgSetBin(player, name, rec, sizeof(rec));
}

/* @ 0x4e4780 (game event 0x1c, the shutdown's first step)  the players' own bindings into RCCars.crs (the maps are
 * freed there; the rebuild's are static). The original's maps always exist (0x4e3280 at the start); the rebuild makes
 * them here if nothing asked for them yet, so the same records are written. */
void inpSaveBindings(void)
{
    static const char *const names[9] = {NULL, "Boost", "Left", "Right", "Forw", "Back", "Jump", "Brake", "Reset"};
    int a;
    if (!s_inited)
        return;
    raceMapsBuild();
    for (a = 1; a < 9; a++)
        crsSaveBinding(&s_own[0].m, "Player1", names[a], a);
    for (a = 1; a < 9; a++)
        crsSaveBinding(&s_own[1].m, "Player2", names[a], a);
}

void inpDeviceChange(void)
{
    if (s_inited && g_modern.gamepad)
        padRescan();
}

/* @ 0x491480  the devices (0x49b1a0: the keyboard 0x49c320, the joysticks of EnumDevices 0x49d5c0; settings 6
 * Inp_Sync and 2 to every device) and the menu map */
static void inpInit(void)
{
    int sync = cfgIntDef(NULL, "Inp_Sync", 0), i;
    memset(&s_kbd, 0, sizeof(s_kbd));
    s_kbd.type = INPDEV_KEYBOARD;
    s_kbd.backend = INPB_KEYBOARD;
    s_kbd.enabled = 1;
    s_kbd.nKeys = INP_MAXKEYS;
    lstrcpyA(s_kbd.name, "Keyboard");
    s_dev[s_nDev++] = &s_kbd;
    if (g_modern.gamepad)
        padInit();                      /* (modern) the pads' four slots, taken out of DirectInput's list */
    if (!padSinkOn())                   /* (test aid RCCARSRE_PADSINK: no real pad is opened) */
        diInit(g_modern.gamepad);
    for (i = 0; i < s_nDev; i++)
        if (s_dev[i]->backend == INPB_DINPUT)
            diSetting(s_dev[i], 6, sync);
    mapInit(&s_menu);
    mapAddDefs(&s_menu.m, s_menuBind, (int)(sizeof(s_menuBind) / sizeof(s_menuBind[0])), NULL);
    if (g_modern.gamepad)
        mapAddDefs(&s_menu.m, s_menuPadBind, (int)(sizeof(s_menuPadBind) / sizeof(s_menuPadBind[0])), NULL);
    for (i = 0; i < s_menu.m.count; i++)    /* 0x490fc0(1) */
        s_menu.a[i].mode = 1;
    s_inited = 1;
    padDeadZone();
}

static void inpTerm(void)
{
    int i;
    if (!s_inited)
        return;
    s_inited = 0;
    if (g_modern.gamepad)
        padTerm();
    diTerm();
    for (i = 0; i < s_nDev; i++)
        if (s_dev[i] != &s_kbd)
            free(s_dev[i]);
    s_nDev = 0;
}

static int s_tapEsc;                /* (rebuild only) the developer command `esc` (devmode.c) */

void inpTapEsc(void)
{
    s_tapEsc = 1;
}

/* @ 0x491bf0  GINP's frame: the devices (0x49b360), then 0x6f to the owner of focus slot 0 (here with the menu map
 * already refreshed, the dialog procedure's 0x490e50) */
static void inpFrame(GMPADDR *self)
{
    GMPADDR *top;
    (void)self;
    kbdFrame();
    diFrame();
    if (g_modern.gamepad)
        padFrame();
    mapUpdate(&s_menu.m, 0);
    if (s_menu.a[INP_PAD_B].flags & 1) {        /* (modern) B / Circle: Esc, marked as the pad's alone */
        if (!(s_menu.a[INP_ESC].flags & 1))
            s_menu.a[INP_ESC].flags |= 1 | INPA_PAD_B_ONLY;
    }
    if (s_tapEsc) {                             /* (developer command `esc`: one press, as the key's) */
        s_tapEsc = 0;
        s_menu.a[INP_ESC].flags |= 1;
        logMsg("INP: developer command esc: Esc pressed once");
    }
    top = gmpGetFocus(0);
    if (top) {
        padMenuBegin(top);                      /* (modern HapticsMenu: what the pad's key does in the menu .. */
        gmpSendMsg(top, 0x6f, g_inpMap, NULL);
        padMenuEnd();                           /* .. is felt in it) */
    }
}

/* @ 0x491280  'GINP' */
static int ginpProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:                    /* 0x491480: the devices and the bindings */
        if (!s_inited)
            inpInit();
        return 1;
    case GMP_DESTROY:                   /* 0x491ba0 */
        inpTerm();
        return 1;
    case GMP_TIMER:
        inpFrame(self);
        return 1;
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:                  /* 0x49b2d0(0 / 1): the devices acquired / released */
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    }
    return 0;
}

/* _GM_INIT_SYS_ADDR_INPUT */
int inpCreateAddress(void)
{
    return gmpCreateAddress(GMP_FOURCC('G', 'I', 'N', 'P'), 0, GMPA_CLASS_TICK | GMPA_VISIBLE, ginpProc, NULL, 0x10) !=
           NULL;
}
