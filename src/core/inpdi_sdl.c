/* The joysticks' DirectInput part in the SDL3 / Linux build (new code, not in the original; 2026-11-17; it replaces
 * src\core\inpdi.c there, build_game_sdl.bat / tools\build_linux.py). The game controllers DirectInput reads on
 * Windows (0x49d5c0 / 0x49d7b0 / 0x49b690 / 0x49ba40: wheels, flight sticks, other pads) come through SDL_Joystick,
 * into the same DIJOYSTATE the original's joystick arithmetic reads (src\core\inpjoy.c joyFrame):
 *   - made once at the start, as EnumDevices did (only the attached ones); with [Controls] Gamepad the controllers SDL
 *     knows as gamepads are left to the gamepad layer (gamepad.c), as inpdi.c leaves the XInput / Sony pads;
 *   - axes 0 .. 5 -> X, Y, Z, Rx, Ry, Rz on -10000 .. 10000 (DIPROP_RANGE of 0x49b690), axes 6 / 7 -> the two
 *     sliders on 0 .. 10000; hats 0 .. 3 -> the POVs in hundredths of a degree (centred 0xffffffff); buttons 0 .. 31
 *     -> 0x80 when down;
 *   - the dead zone (0x49b910 setting 4: DIPROP_DEADZONE = joyDeadZoneDI's dwData of 10000) applied here as
 *     DirectInput does it: within it 0, beyond it the rest of the travel stretched to the full range;
 *   - neutral while the game is not in front, and after the return until at rest (inpdi.c diFocusGate);
 *   - a controller that is unplugged reads as failed polls (no values), as DirectInput's lost device.
 * The key names: the keyboard's from SDL (plat_sdl.c platKeyName; DirectInput's GetObjectInfo on Windows), a joystick
 * key's the original's text for a device without a DirectInput object name (0x49be50's failure path). */
#include <windows.h>
#include <stdlib.h>
#include <string.h>
#include <SDL3/SDL.h>
#include "gm.h"
#include "gminput.h"
#include "gamepad.h"
#include "plat.h"

typedef struct SDLJOY {
    SDL_Joystick *j;
    long deadZone;                  /* DIPROP_DEADZONE's dwData (0 .. 10000) */
} SDLJOY;

int diInit(int skipModern)
{
    int n = 0, i, made = 0;
    SDL_JoystickID *ids;
    if (!SDL_WasInit(SDL_INIT_JOYSTICK) && !SDL_InitSubSystem(SDL_INIT_JOYSTICK)) {
        logWarn("INP: SDL's joysticks can't start: %s", SDL_GetError());
        return 0;
    }
    ids = SDL_GetJoysticks(&n);
    for (i = 0; ids && i < n; i++) {
        SDL_Joystick *j;
        SDLJOY *sj;
        INPDEV *d;
        const char *name = SDL_GetJoystickNameForID(ids[i]);
        if (skipModern && SDL_IsGamepad(ids[i])) {
            logLevel(5, "INP: SDL joystick '%s' left to the gamepad layer\n", name ? name : "?");
            continue;
        }
        if (!(j = SDL_OpenJoystick(ids[i])))
            continue;
        sj = (SDLJOY *)calloc(1, sizeof(*sj));
        d = sj ? inpDevAdd(INPDEV_JOYSTICK, INPB_DINPUT, name ? name : "Joystick") : NULL;
        if (!d) {
            free(sj);
            SDL_CloseJoystick(j);
            continue;
        }
        sj->j = j;
        d->impl = sj;
        diSetting(d, 4, (int)(d->deadZone * 100.0f));
        logMsg("INP: SDL joystick '%s' (%04x:%04x, %i axes, %i hats, %i buttons)", name ? name : "?",
               SDL_GetJoystickVendor(j), SDL_GetJoystickProduct(j), SDL_GetNumJoystickAxes(j),
               SDL_GetNumJoystickHats(j), SDL_GetNumJoystickButtons(j));
        made++;
    }
    SDL_free(ids);
    logMsg("INP: SDL build: %i joystick(s) through SDL_Joystick%s", made, skipModern ? " (the pads through SDL_Gamepad)" : "");
    return 1;
}

void diTerm(void)
{
    int i;
    for (i = 0; i < inpDevCount(); i++) {
        INPDEV *d = inpDevGet(i);
        if (d->backend == INPB_DINPUT && d->impl) {
            SDLJOY *sj = (SDLJOY *)d->impl;
            SDL_CloseJoystick(sj->j);
            free(sj);
            d->impl = NULL;
        }
    }
}

/* the focus gate of inpdi.c (the same rule) */
static void focusGate(int i, INPJOYSTATE *js)
{
    static unsigned char hold[64];
    int k, rest;
    if (i < 0 || i >= 64)
        return;
    if (padInputOn() && !hold[i])
        return;
    rest = labs(js->lX) < 2500 && labs(js->lY) < 2500 && labs(js->lRx) < 2500 && labs(js->lRy) < 2500 &&
           (js->pov[0] & 0xffff) == 0xffff;
    for (k = 0; k < 32 && rest; k++)
        rest = !(js->button[k] & 0x80);
    if (padInputOn() && rest) {
        hold[i] = 0;
        return;
    }
    hold[i] = 1;
    memset(js, 0, sizeof(*js));
    js->pov[0] = js->pov[1] = js->pov[2] = js->pov[3] = 0xffffffffu;
}

/* an axis on -10000 .. 10000 with DirectInput's dead zone */
static long axisDI(Sint16 v, long dz)
{
    long x = (long)v * 10000 / 32767, a = labs(x);
    if (x < -10000)
        x = -10000;
    if (dz <= 0)
        return x;
    if (a <= dz)
        return 0;
    a = (a - dz) * 10000 / (10000 - dz);
    return x < 0 ? -a : a;
}

void diFrame(void)
{
    static const unsigned long hat[16] = {0xffffffffu, 0, 9000, 4500, 18000, 0xffffffffu, 13500, 0xffffffffu,
                                          27000, 31500, 0xffffffffu, 0xffffffffu, 22500, 0xffffffffu, 0xffffffffu,
                                          0xffffffffu};    /* SDL's bits: up 1, right 2, down 4, left 8 */
    int i, k;
    SDL_UpdateJoysticks();
    for (i = 0; i < inpDevCount(); i++) {
        INPDEV *d = inpDevGet(i);
        SDLJOY *sj;
        INPJOYSTATE js;
        long *axes[6];
        int na, nh, nb;
        if (d->backend != INPB_DINPUT || !(sj = (SDLJOY *)d->impl))
            continue;
        if (!SDL_JoystickConnected(sj->j)) {
            joyFrame(d, NULL, JOYREAD_POLL_FAILED);
            continue;
        }
        memset(&js, 0, sizeof(js));
        axes[0] = &js.lX, axes[1] = &js.lY, axes[2] = &js.lZ, axes[3] = &js.lRx, axes[4] = &js.lRy, axes[5] = &js.lRz;
        na = SDL_GetNumJoystickAxes(sj->j);
        for (k = 0; k < na && k < 6; k++)
            *axes[k] = axisDI(SDL_GetJoystickAxis(sj->j, k), sj->deadZone);
        for (k = 6; k < na && k < 8; k++)
            js.slider[k - 6] = (long)((SDL_GetJoystickAxis(sj->j, k) + 32768L) * 10000L / 65535L);
        nh = SDL_GetNumJoystickHats(sj->j);
        for (k = 0; k < 4; k++)
            js.pov[k] = k < nh ? hat[SDL_GetJoystickHat(sj->j, k) & 15] : 0xffffffffu;
        nb = SDL_GetNumJoystickButtons(sj->j);
        for (k = 0; k < nb && k < 32; k++)
            js.button[k] = SDL_GetJoystickButton(sj->j, k) ? 0x80 : 0;
        focusGate(i, &js);
        joyFrame(d, &js, JOYREAD_OK);
    }
}

/* @ 0x49b910  the joystick's settings: 3 sensitivity, 4 the dead zone (DIPROP_DEADZONE: applied in diFrame), 6 */
void diSetting(INPDEV *d, int which, int value)
{
    if (which == 3)
        d->sens = (float)((double)(unsigned)value * 0.01f);
    else if (which == 6)
        d->setting6 = value;
    else if (which == 4) {
        long dz = (long)joyDeadZoneDI(value, &d->deadZone);
        if (d->impl)
            ((SDLJOY *)d->impl)->deadZone = dz < 0 ? 0 : dz > 9999 ? 9999 : dz;
    }
}

/* @ 0x49c890 (its DirectInput part)  a keyboard key's name: SDL's name of the key */
const char *diKeyboardKeyName(int dik)
{
    static char s_name[MAX_PATH];
    lstrcpynA(s_name, platKeyName((unsigned)dik), sizeof(s_name));
    return s_name;
}

/* @ 0x49be50  a joystick key's name: "JOY", the buttons " A" .., the axes / hats by their side (table 0x49c214) */
const char *diJoyKeyName(INPDEV *d, int key)
{
    static const char *const side[0x24] = {
        " (Forw)", " (Back)", " (Forw)", " (Back)", "1 Push", "1 Pull", " (Forw)", " (Back)", " (Forw)", " (Back)",
        "2 Push", "2 Pull", " Rudder1 Left", " Rudder1 Right", " (Forw)", " (Back)", " (Forw)", " (Back)", "", "",
        " (Left)", " (Right)", " (Up)", " (Down)", " (Left)", " (Right)", " (Up)", " (Down)",
        " (Left)", " (Right)", " (Up)", " (Down)", " (Left)", " (Right)", " (Up)", " (Down)"};
    static char s_name[0x200];
    (void)d;
    lstrcpyA(s_name, "JOY");
    if (key >= 1 && key <= 0x16) {
        wsprintfA(s_name + 3, " %c", key + 0x40);
        return s_name;
    }
    if (key < 0x17 || key > 0x3a)
        return s_name;
    lstrcatA(s_name, side[key - 0x17]);
    return s_name;
}
