/* The joysticks through DirectInput 8, as the original's device manager makes them (0x49d5c0: EnumDevices of the
 * game controllers that are attached, 0x49d7b0 creates a joystick 0x49b690 for every one whose GetDeviceStatus is
 * DI_OK or DI_NOTATTACHED) and reads them (0x49ba40, the arithmetic in src\core\inpjoy.c).
 * 0x49b690: CreateDevice, SetDataFormat(c_dfDIJoystick2, 0x557afc: 0x110 bytes, 0xa4 objects), DIPROP_RANGE by
 * offset -10000 .. 10000 on X, Y, Z, Rx, Ry, Rz and 0 .. 10000 on the two sliders, the dead zone setting 10
 * (0x49b910(4): DIPROP_DEADZONE (0.1)^2 * 5000 = 50). No SetCooperativeLevel (DirectInput's default).
 * Rebuild only: the devices are acquired when they are made (the original's GMP_INIT_APP 0x49b2d0(1)) and again
 * when a read finds them not acquired; with [Controls] Gamepad the XInput devices (their HID path has "IG_") and the
 * Sony pads are left out, src\modern\gamepad.c reads them. */
#define DIRECTINPUT_VERSION 0x0800
#include <windows.h>
#include <dinput.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gminput.h"
#include "gamepad.h"

static IDirectInput8A *s_di;
static IDirectInputDevice8A *s_kbdNames;   /* the keyboard (0x49c320's DirectInput device), here for its key names only */
static int s_skipModern;
static DWORD s_xIds[32];            /* the XInput devices' MAKELONG(vendor, product) */
static int s_nX;

static unsigned hexAt(const char *s)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < 4 && s[i]; i++) {
        char c = s[i];
        v = v * 16 + (unsigned)(c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 :
                                c >= 'A' && c <= 'F' ? c - 'A' + 10 : 0);
    }
    return v;
}

/* the XInput devices among the HID devices (the raw input list: "IG_" in the name) */
static void xinputIds(void)
{
    RAWINPUTDEVICELIST list[64];
    UINT n = 64, i;
    s_nX = 0;
    if (GetRawInputDeviceList(list, &n, sizeof(RAWINPUTDEVICELIST)) == (UINT)-1)
        return;
    for (i = 0; i < n && s_nX < 32; i++) {
        char name[512], *v, *p;
        UINT size = sizeof(name);
        if (list[i].dwType != RIM_TYPEHID)
            continue;
        if (GetRawInputDeviceInfoA(list[i].hDevice, RIDI_DEVICENAME, name, &size) == (UINT)-1)
            continue;
        name[sizeof(name) - 1] = 0;
        CharUpperA(name);
        if (!strstr(name, "IG_") || !(v = strstr(name, "VID_")) || !(p = strstr(name, "PID_")))
            continue;
        s_xIds[s_nX++] = MAKELONG(hexAt(v + 4), hexAt(p + 4));
    }
}

static int isModernPad(const DIDEVICEINSTANCEA *inst)
{
    DWORD id = inst->guidProduct.Data1;
    int i;
    if (padHidKind(LOWORD(id), HIWORD(id)))
        return 1;
    for (i = 0; i < s_nX; i++)
        if (s_xIds[i] == id)
            return 1;
    return 0;
}

/* @ 0x49b690 */
static void joyCreate(const DIDEVICEINSTANCEA *inst)
{
    static const DWORD axes[6] = {DIJOFS_X, DIJOFS_Y, DIJOFS_Z, DIJOFS_RX, DIJOFS_RY, DIJOFS_RZ};
    IDirectInputDevice8A *dev = NULL;
    DIPROPRANGE r;
    INPDEV *d;
    int i;
    if (FAILED(IDirectInput8_CreateDevice(s_di, &inst->guidInstance, &dev, NULL)) || !dev)
        return;
    IDirectInputDevice8_SetDataFormat(dev, &c_dfDIJoystick2);
    memset(&r, 0, sizeof(r));
    r.diph.dwSize = sizeof(r);
    r.diph.dwHeaderSize = sizeof(r.diph);
    r.diph.dwHow = DIPH_BYOFFSET;
    r.lMin = -10000;
    r.lMax = 10000;
    for (i = 0; i < 6; i++) {
        r.diph.dwObj = axes[i];
        IDirectInputDevice8_SetProperty(dev, DIPROP_RANGE, &r.diph);
    }
    r.lMin = 0;
    r.lMax = 10000;
    r.diph.dwObj = DIJOFS_SLIDER(0);
    IDirectInputDevice8_SetProperty(dev, DIPROP_RANGE, &r.diph);
    r.diph.dwObj = DIJOFS_SLIDER(1);
    IDirectInputDevice8_SetProperty(dev, DIPROP_RANGE, &r.diph);
    d = inpDevAdd(INPDEV_JOYSTICK, INPB_DINPUT, inst->tszProductName);
    if (!d) {
        IDirectInputDevice8_Release(dev);
        return;
    }
    d->impl = dev;
    diSetting(d, 4, (int)(d->deadZone * 100.0f));
    IDirectInputDevice8_Acquire(dev);
    logMsg("INP: DirectInput joystick '%s' (%04x:%04x)", inst->tszProductName, LOWORD(inst->guidProduct.Data1),
           HIWORD(inst->guidProduct.Data1));
}

/* @ 0x49d7b0  EnumDevices' callback */
static BOOL CALLBACK enumJoy(LPCDIDEVICEINSTANCEA inst, LPVOID ctx)
{
    HRESULT st = IDirectInput8_GetDeviceStatus(s_di, &inst->guidInstance);
    (void)ctx;
    if (st != DI_OK && st != DI_NOTATTACHED)
        return DIENUM_CONTINUE;
    if (s_skipModern && isModernPad(inst)) {
        logLevel(5, "INP: DirectInput '%s' left to the gamepad layer\n", inst->tszProductName);
        return DIENUM_CONTINUE;
    }
    joyCreate(inst);
    return DIENUM_CONTINUE;
}

/* @ 0x49d5c0 (the joysticks)  skipModern: [Controls] Gamepad reads the XInput and Sony pads itself */
int diInit(int skipModern)
{
    s_skipModern = skipModern;
    if (FAILED(DirectInput8Create(GetModuleHandleA(NULL), DIRECTINPUT_VERSION, &IID_IDirectInput8A, (void **)&s_di,
                                  NULL)) || !s_di) {
        logWarn("INP: DirectInput8Create failed: no DirectInput joysticks");
        s_di = NULL;
        return 0;
    }
    if (skipModern)
        xinputIds();
    IDirectInput8_EnumDevices(s_di, DI8DEVCLASS_GAMECTRL, enumJoy, NULL, DIEDFL_ATTACHEDONLY);
    /* (interim: the rebuild's keyboard comes from the window's key messages) the keyboard device is made only for
     * its key names (0x49c890: GetObjectInfo); it is never acquired */
    if (FAILED(IDirectInput8_CreateDevice(s_di, &GUID_SysKeyboard, &s_kbdNames, NULL)) || !s_kbdNames)
        s_kbdNames = NULL;
    else
        IDirectInputDevice8_SetDataFormat(s_kbdNames, &c_dfDIKeyboard);
    return 1;
}

void diTerm(void)
{
    int i;
    for (i = 0; i < inpDevCount(); i++) {
        INPDEV *d = inpDevGet(i);
        if (d->backend == INPB_DINPUT && d->impl) {
            IDirectInputDevice8A *dev = (IDirectInputDevice8A *)d->impl;
            IDirectInputDevice8_Unacquire(dev);
            IDirectInputDevice8_Release(dev);
            d->impl = NULL;
        }
    }
    if (s_kbdNames)
        IDirectInputDevice8_Release(s_kbdNames);
    s_kbdNames = NULL;
    if (s_di)
        IDirectInput8_Release(s_di);
    s_di = NULL;
}

/* (modern, user-approved fix 2026-11-15: a joystick drove the game in the background) the state neutral while the
 * game's window is not in front; after the return neutral until the buttons, the main axes and the hat are at rest,
 * so nothing held fires as a new press */
static void diFocusGate(int i, INPJOYSTATE *js)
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

/* @ 0x49b360 / 0x49ba40  every DirectInput joystick's frame: Poll (DIERR_INPUTLOST: acquired again, no values this
 * frame), GetDeviceState, the values */
void diFrame(void)
{
    int i;
    for (i = 0; i < inpDevCount(); i++) {
        INPDEV *d = inpDevGet(i);
        IDirectInputDevice8A *dev;
        DIJOYSTATE2 st;
        INPJOYSTATE js;
        HRESULT hr;
        if (d->backend != INPB_DINPUT || !(dev = (IDirectInputDevice8A *)d->impl))
            continue;
        hr = IDirectInputDevice8_Poll(dev);
        if (FAILED(hr)) {
            if (hr == DIERR_INPUTLOST || hr == DIERR_NOTACQUIRED)   /* (DIERR_NOTACQUIRED: rebuild only) */
                IDirectInputDevice8_Acquire(dev);
            joyFrame(d, NULL, JOYREAD_POLL_FAILED);
            continue;
        }
        memset(&st, 0, sizeof(st));
        if (FAILED(IDirectInputDevice8_GetDeviceState(dev, sizeof(st), &st))) {
            joyFrame(d, NULL, JOYREAD_STATE_FAILED);
            continue;
        }
        memcpy(&js, &st, sizeof(js));       /* DIJOYSTATE2's first 0x50 bytes */
        diFocusGate(i, &js);                /* (modern: only while the game is in front, gamepad.c padInputOn) */
        joyFrame(d, &js, JOYREAD_OK);
    }
}

/* @ 0x49b910  the joystick's settings: 3 sensitivity (+ 0x260 = v / 100), 4 the dead zone (+ 0x25c = v / 100 and
 * DIPROP_DEADZONE on the whole device), 6 (+ 0x258) */
void diSetting(INPDEV *d, int which, int value)
{
    if (which == 3)
        d->sens = (float)((double)(unsigned)value * 0.01f);
    else if (which == 6)
        d->setting6 = value;
    else if (which == 4) {
        DIPROPDWORD p;
        memset(&p, 0, sizeof(p));
        p.diph.dwSize = sizeof(p);
        p.diph.dwHeaderSize = sizeof(p.diph);
        p.diph.dwHow = DIPH_DEVICE;
        p.dwData = (DWORD)joyDeadZoneDI(value, &d->deadZone);
        if (d->impl)
            IDirectInputDevice8_SetProperty((IDirectInputDevice8A *)d->impl, DIPROP_DEADZONE, &p.diph);
    }
}

/* @ 0x49c890 (its DirectInput part)  a keyboard key's name: GetObjectInfo of the DIK code by offset; "" when it fails
 * (the original returns its zeroed local's tszName) */
const char *diKeyboardKeyName(int dik)
{
    static char s_name[MAX_PATH];
    DIDEVICEOBJECTINSTANCEA o;
    memset(&o, 0, sizeof(o));
    o.dwSize = sizeof(o);                           /* 0x13c */
    s_name[0] = 0;
    if (s_kbdNames && SUCCEEDED(IDirectInputDevice8_GetObjectInfo(s_kbdNames, &o, (DWORD)dik, DIPH_BYOFFSET)))
        lstrcpynA(s_name, o.tszName, sizeof(s_name));
    return s_name;
}

/* @ 0x49be50  a joystick key's name (0x1493830): "JOY", then for the buttons 1 .. 0x16 " " and the button's
 * DirectInput name (GetObjectInfo of DIJOFS_BUTTON(key - 1)), or " A" .. when that fails; for the axes, sliders and
 * POV hats " " and the object's name (when GetObjectInfo answers) and the side (table 0x49c214); nothing more for
 * the other keys. A device without a DirectInput object (the modern pads) gets the failure's text. */
const char *diJoyKeyName(INPDEV *d, int key)
{
    static const struct {
        unsigned char ofs;
        const char *side;
    } s_obj[0x24] = {                               /* the keys 0x17 .. 0x3a */
        {0x00, " (Forw)"}, {0x00, " (Back)"}, {0x04, " (Forw)"}, {0x04, " (Back)"}, {0x00, "1 Push"},
        {0x00, "1 Pull"}, {0x08, " (Forw)"}, {0x08, " (Back)"}, {0x14, " (Forw)"}, {0x14, " (Back)"},
        {0x00, "2 Push"}, {0x00, "2 Pull"}, {0x00, " Rudder1 Left"}, {0x00, " Rudder1 Right"}, {0x10, " (Forw)"},
        {0x10, " (Back)"}, {0x0c, " (Forw)"}, {0x0c, " (Back)"}, {0x18, ""}, {0x1c, ""},
        {0x20, " (Left)"}, {0x20, " (Right)"}, {0x20, " (Up)"}, {0x20, " (Down)"},
        {0x24, " (Left)"}, {0x24, " (Right)"}, {0x24, " (Up)"}, {0x24, " (Down)"},
        {0x28, " (Left)"}, {0x28, " (Right)"}, {0x28, " (Up)"}, {0x28, " (Down)"},
        {0x2c, " (Left)"}, {0x2c, " (Right)"}, {0x2c, " (Up)"}, {0x2c, " (Down)"}};
    static char s_name[0x200];
    IDirectInputDevice8A *dev = d && d->backend == INPB_DINPUT ? (IDirectInputDevice8A *)d->impl : NULL;
    DIDEVICEOBJECTINSTANCEA o;
    int ok;
    lstrcpyA(s_name, "JOY");
    memset(&o, 0, sizeof(o));
    o.dwSize = sizeof(o);
    if (key >= 1 && key <= 0x16) {
        ok = dev && SUCCEEDED(IDirectInputDevice8_GetObjectInfo(dev, &o, (DWORD)(key + 0x2f), DIPH_BYOFFSET));
        if (ok)
            wsprintfA(s_name + 3, " %s", o.tszName);
        else
            wsprintfA(s_name + 3, " %c", key + 0x40);
        return s_name;
    }
    if (key < 0x17 || key > 0x3a)
        return s_name;
    if (dev && SUCCEEDED(IDirectInputDevice8_GetObjectInfo(dev, &o, s_obj[key - 0x17].ofs, DIPH_BYOFFSET)))
        wsprintfA(s_name + 3, " %s", o.tszName);
    lstrcatA(s_name, s_obj[key - 0x17].side);
    return s_name;
}
