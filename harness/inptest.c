/* The input layer's arithmetic (src\core\inpjoy.c, src\phys\carctrl.c) against the mapped original, and the
 * gamepad reports (src\modern\padhid.c) with made-up reports:
 *  - 0x49ba40 the joystick's frame: a made-up joystick object (+ 0x250 a made-up IDirectInputDevice8 whose Poll /
 *    GetDeviceState answer the test's state; the r3d sine / cosine tables 0x585e80 / 0x585e88 filled as r3dInit
 *    0x408d00 does), random axes, sliders, POVs, buttons, rest values and failures; every POV value once;
 *  - 0x49bd70 / 0x49c830 the joystick's and the keyboard's key flags;
 *  - 0x49b910(4) the dead zone (the made-up device's SetProperty records DIPROP_DEADZONE);
 *  - 0x4910e0 the binding match (a made-up device whose vtable + 0x34 answers the test's key flags);
 *  - 0x4f3220 the control's value (0x4870c0 and the configuration read 0x404770 patched to answer the test's
 *    players and sensitivity);
 *  - padhid.c: DualShock 4 / DualSense input reports (USB, Bluetooth), the output reports' layout and CRC-32,
 *    padToJoyState's dead zone, and a pad through joyFrame into the original's key codes. */
#include <windows.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "peload.h"
#include "rc_base.h"
#include "gminput.h"
#include "gamepad.h"
#include "inflate.h"

typedef char check_bind[sizeof(INPBIND) == 0x18 ? 1 : -1];
typedef char check_action[sizeof(INPACTION) == 0x6c ? 1 : -1];
typedef char check_state[sizeof(INPJOYSTATE) == 0x50 ? 1 : -1];

static unsigned s_seed = 4911007;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (s_seed >> 8) & 0xffffff;
}

static int irand(int lo, int hi)
{
    return lo + (int)(rnd() % (unsigned)(hi - lo + 1));
}

static float frand(float lo, float hi)
{
    return lo + (hi - lo) * (float)(rnd() & 0xffff) / 65535.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

static void patchJmp(unsigned at, const void *to, unsigned char *saved)
{
    DWORD old;
    unsigned char code[5];
    code[0] = 0xe9;
    *(int *)(code + 1) = (int)((unsigned)(uintptr_t)to - (at + 5));
    VirtualProtect((void *)(uintptr_t)at, 5, PAGE_EXECUTE_READWRITE, &old);
    if (saved)
        memcpy(saved, (void *)(uintptr_t)at, 5);
    memcpy((void *)(uintptr_t)at, code, 5);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)at, 5);
}

static void unpatch(unsigned at, const unsigned char *saved)
{
    memcpy((void *)(uintptr_t)at, saved, 5);
    FlushInstructionCache(GetCurrentProcess(), (void *)(uintptr_t)at, 5);
}

/* ---- a made-up IDirectInputDevice8 ---- */
static HRESULT s_pollHr, s_stateHr;
static unsigned char s_state[0x110];
static int s_acquired;
static DWORD s_propData;
static int s_propN;

static HRESULT __stdcall fakePoll(void *self) { (void)self; return s_pollHr; }
static HRESULT __stdcall fakeState(void *self, DWORD size, void *buf)
{
    (void)self;
    if (s_stateHr >= 0)
        memcpy(buf, s_state, size < sizeof(s_state) ? size : sizeof(s_state));
    return s_stateHr;
}
static HRESULT __stdcall fakeSetProp(void *self, const void *guid, const DWORD *hdr)
{
    (void)self;
    if ((uintptr_t)guid == 5) {             /* DIPROP_DEADZONE */
        s_propData = hdr[4];
        s_propN++;
    }
    return 0;
}
static void *s_diVtbl[64];
static void *s_diDev[1] = {s_diVtbl};

/* the joystick object's vtable + 0x20 (0x49ba20 with 1 on DIERR_INPUTLOST) */
static void __fastcall fakeAcquire(void *self, void *edx, int on) { (void)self; (void)edx; (void)on; s_acquired++; }
static void *s_joyVtbl[64];

/* ---- the binding match's device: vtable + 0x34 = the key's flags from a table ---- */
static unsigned s_keyFlags[256];
static unsigned __fastcall fakeFlags(void *self, void *edx, int key) { (void)self; (void)edx; return s_keyFlags[key & 0xff]; }
static void *s_flagVtbl[64];
static unsigned myFlags(void *dev, int key) { (void)dev; return s_keyFlags[key & 0xff]; }

static void trigTables(void)
{
    static float sinT[3600], cosT[3600];
    int i;
    float k01 = 0.1f, kdeg = 0.0174533f;    /* [0x554408], [0x5543a4] */
    for (i = 0; i < 3600; i++) {            /* r3dInit 0x408d00: fild i, * 0.1f, * 0.0174533f, fcos / fsin */
        float c, s;
        __asm {
            fild i
            fmul k01
            fmul kdeg
            fcos
            fstp c
            fild i
            fmul k01
            fmul kdeg
            fsin
            fstp s
        }
        cosT[i] = c;
        sinT[i] = s;
    }
    ORIG(float *, 0x585e80) = sinT;
    ORIG(float *, 0x585e88) = cosT;
}

static void randState(INPJOYSTATE *s, int povOnly)
{
    long *ax = &s->lX;
    int i;
    memset(s, 0, sizeof(*s));
    if (!povOnly) {
        for (i = 0; i < 6; i++)
            ax[i] = rnd() % 5 == 0 ? 0 : rnd() % 7 == 0 ? (rnd() & 1 ? 10000 : -10000) : irand(-10000, 10000);
        s->slider[0] = irand(0, 10000);
        s->slider[1] = rnd() % 4 == 0 ? 0 : irand(0, 10000);
        for (i = 0; i < 32; i++)
            s->button[i] = rnd() % 3 == 0 ? 0x80 : rnd() % 9 == 0 ? (unsigned char)rnd() : 0;
    }
    for (i = 0; i < 4; i++) {
        int k = (int)(rnd() % 4);
        s->pov[i] = k == 0 ? 0xffffffffu : k == 1 ? (unsigned)irand(0, 7) * 4500u : k == 2 ? 0x0000ffffu :
                    (unsigned)irand(0, 35999);
    }
}

static int testJoyFrame(int iters)
{
    typedef void (__fastcall *f_frame)(void *self, void *edx, int frame);
    static unsigned char obj[0x600];
    INPDEV d;
    long calls = 0, bad = 0, povBad = 0;
    int i, k, n = iters > 20000 ? 20000 : iters;
    memset(s_diVtbl, 0, sizeof(s_diVtbl));
    s_diVtbl[0x64 / 4] = (void *)fakePoll;
    s_diVtbl[0x24 / 4] = (void *)fakeState;
    s_diVtbl[0x18 / 4] = (void *)fakeSetProp;
    s_joyVtbl[0x20 / 4] = (void *)fakeAcquire;
    trigTables();
    memset(&d, 0, sizeof(d));
    for (i = 0; i < n; i++) {
        INPJOYSTATE st;
        int status = rnd() % 9 == 0 ? (int)(rnd() % 3) : JOYREAD_OK, lost = 0;
        randState(&st, 0);
        memset(obj, 0, sizeof(obj));
        *(void **)obj = s_joyVtbl;
        *(void **)(obj + 0x250) = s_diDev;
        for (k = 0; k < INP_JOYKEYS; k++) {
            d.cur[k] = rnd() % 3 ? 0.0f : frand(0.0f, 1.0f);
            d.prev[k] = frand(0.0f, 1.0f);
            d.rest[k] = rnd() % 4 ? 0.0f : frand(-0.2f, 1.0f);
        }
        d.nRest = rnd() % 3 == 0 ? irand(0, 20) : 0;
        memcpy(obj + 0x264, d.cur, INP_JOYKEYS * 4);
        memcpy(obj + 0x350, d.prev, INP_JOYKEYS * 4);
        memcpy(obj + 0x43c, d.rest, INP_JOYKEYS * 4);
        *(int *)(obj + 0x528) = d.nRest;
        memcpy(s_state, &st, sizeof(st));
        s_pollHr = status == JOYREAD_POLL_FAILED ? (rnd() & 1 ? (HRESULT)0x8007001e : E_FAIL) : (rnd() & 1 ? 0 : 1);
        lost = s_pollHr == (HRESULT)0x8007001e;
        s_stateHr = status == JOYREAD_STATE_FAILED ? E_FAIL : 0;
        s_acquired = 0;
        ORIG_FN(f_frame, 0x49ba40)(obj, NULL, i);
        joyFrame(&d, &st, status);
        calls++;
        if (memcmp(obj + 0x264, d.cur, INP_JOYKEYS * 4) || memcmp(obj + 0x350, d.prev, INP_JOYKEYS * 4) ||
            memcmp(obj + 0x43c, d.rest, INP_JOYKEYS * 4) || *(int *)(obj + 0x528) != d.nRest ||
            s_acquired != lost) {
            if (bad < 4)
                printf("  joyFrame #%d status %d differs\n", i, status);
            bad++;
        }
    }
    /* every POV value (and the centred ones) on hat 0 .. 3 */
    for (i = 0; i <= 36000; i++) {
        INPJOYSTATE st;
        memset(&st, 0, sizeof(st));
        st.pov[0] = i == 36000 ? 0xffffffffu : (unsigned)i;
        st.pov[1] = st.pov[2] = st.pov[3] = (unsigned)((i * 7) % 36000);
        memset(obj, 0, sizeof(obj));
        *(void **)obj = s_joyVtbl;
        *(void **)(obj + 0x250) = s_diDev;
        memset(&d, 0, sizeof(d));
        memcpy(s_state, &st, sizeof(st));
        s_pollHr = 0;
        s_stateHr = 0;
        ORIG_FN(f_frame, 0x49ba40)(obj, NULL, i);
        joyFrame(&d, &st, JOYREAD_OK);
        calls++;
        if (memcmp(obj + 0x264, d.cur, INP_JOYKEYS * 4)) {
            if (povBad < 4)
                printf("  POV %d differs\n", i);
            povBad++;
        }
    }
    return line("joyFrame 0x49ba40", calls, bad + povBad);
}

static int testKeyFlags(int iters)
{
    typedef unsigned (__fastcall *f_flags)(void *self, void *edx, int key);
    static unsigned char obj[0xa00];
    static const float pick[] = {0.0f, 0.39f, 0.4f, 0.41f, 0.5f, 0.59f, 0.6f, 0.61f, 1.0f, 1e-7f, 0.9999999f};
    INPDEV d;
    long calls = 0, bad = 0, kcalls = 0, kbad = 0;
    int i, n = iters > 50000 ? 50000 : iters;
    for (i = 0; i < n; i++) {
        int key = irand(-2, 0x3d), k;
        unsigned a, b;
        memset(&d, 0, sizeof(d));
        memset(obj, 0, sizeof(obj));
        for (k = 0; k < INP_JOYKEYS; k++) {
            d.cur[k] = rnd() & 1 ? pick[rnd() % 11] : frand(0.0f, 1.0f);
            d.prev[k] = rnd() & 1 ? pick[rnd() % 11] : frand(0.0f, 1.0f);
            d.rest[k] = rnd() % 3 ? 0.0f : rnd() & 1 ? 1e-7f : frand(0.0f, 1.0f);
        }
        d.nRest = rnd() % 3 ? 0 : irand(-1, 5);
        memcpy(obj + 0x264, d.cur, INP_JOYKEYS * 4);
        memcpy(obj + 0x350, d.prev, INP_JOYKEYS * 4);
        memcpy(obj + 0x43c, d.rest, INP_JOYKEYS * 4);
        *(int *)(obj + 0x528) = d.nRest;
        a = ORIG_FN(f_flags, 0x49bd70)(obj, NULL, key);
        b = joyKeyFlags(&d, key);
        calls++;
        if (a != b) {
            if (bad < 4)
                printf("  joyKeyFlags key 0x%x: %u / %u\n", key, a, b);
            bad++;
        }
        /* the keyboard: + 0x41c this frame, + 0x5c0 the last */
        key = irand(-2, 0x6b);
        memset(&d, 0, sizeof(d));
        memset(obj, 0, sizeof(obj));
        for (k = 0; k < INP_MAXKEYS; k++) {
            d.cur[k] = rnd() % 5 ? (float)(rnd() & 1) : pick[rnd() % 11];
            d.prev[k] = rnd() % 5 ? (float)(rnd() & 1) : pick[rnd() % 11];
        }
        memcpy(obj + 0x41c, d.cur, INP_MAXKEYS * 4);
        memcpy(obj + 0x5c0, d.prev, INP_MAXKEYS * 4);
        a = ORIG_FN(f_flags, 0x49c830)(obj, NULL, key);
        b = kbdKeyFlags(&d, key);
        kcalls++;
        if (a != b) {
            if (kbad < 4)
                printf("  kbdKeyFlags key 0x%x: %u / %u\n", key, a, b);
            kbad++;
        }
    }
    return line("joyKeyFlags 49bd70", calls, bad) + line("kbdKeyFlags 49c830", kcalls, kbad);
}

static int testDeadZone(void)
{
    typedef int (__fastcall *f_set)(void *self, void *edx, int which, int value);
    static unsigned char obj[0x600];
    long calls = 0, bad = 0;
    int v;
    for (v = -5; v <= 300; v++) {
        float dz = 0.0f;
        int mine, value = v == 300 ? 0x7fffffff : v;
        memset(obj, 0, sizeof(obj));
        *(void **)(obj + 0x250) = s_diDev;
        s_propN = 0;
        ORIG_FN(f_set, 0x49b910)(obj, NULL, 4, value);
        mine = joyDeadZoneDI(value, &dz);
        calls++;
        if (s_propN != 1 || (int)s_propData != mine || memcmp(obj + 0x25c, &dz, 4)) {
            if (bad < 4)
                printf("  dead zone %d: %d / %d\n", value, (int)s_propData, mine);
            bad++;
        }
    }
    return line("joyDeadZone 49b910", calls, bad);
}

static int testMatch(int iters)
{
    typedef void (__stdcall *f_match)(int index, int n, INPACTION *a, float *values, int type, void *dev);
    static void *fakeDev[2] = {s_flagVtbl, NULL}, *otherDev[2] = {s_flagVtbl, NULL};
    long calls = 0, bad = 0;
    int i, n = iters > 50000 ? 50000 : iters;
    s_flagVtbl[0x34 / 4] = (void *)fakeFlags;
    for (i = 0; i < n; i++) {
        INPACTION a, b;
        float va[256], vb[256];
        int k, j, combo = irand(1, 3), type = irand(1, 3);
        void *dev = fakeDev;
        memset(&a, 0, sizeof(a));
        for (k = 0; k < 4; k++) {
            INPBIND *bd = &a.bind[k];
            bd->count = rnd() % 4 ? irand(0, 3) : combo;
            for (j = 0; j < 3; j++)
                bd->key[j] = irand(0, 24);
            bd->type = rnd() % 3 ? type : irand(0, 3);
            bd->dev = rnd() % 3 == 0 ? NULL : rnd() % 4 == 0 ? (INPDEV *)otherDev : (INPDEV *)fakeDev;
        }
        a.mode = rnd() % 9 == 0 ? irand(3, 4) : irand(0, 2);
        a.value = rnd() & 1 ? 0.0f : frand(0.0f, 3.0f);
        a.flags = rnd() & 1 ? 0 : rnd() & 0xff;
        for (k = 0; k < 256; k++) {
            unsigned r = rnd() % 6;
            va[k] = r == 0 ? 0.0f : r == 1 ? 1.0f : r == 2 ? 1e-7f : r == 3 ? 1e-6f : frand(0.0f, 1.0f);
            s_keyFlags[k] = rnd() % 3 ? 0 : rnd() & 0xf;
        }
        b = a;
        memcpy(vb, va, sizeof(va));
        ORIG_FN(f_match, 0x4910e0)(irand(0, 99), combo, &a, va, type, dev);
        inpMatchAction(combo, &b, vb, type, dev, myFlags);
        calls++;
        if (memcmp(&a, &b, sizeof(a)) || memcmp(va, vb, sizeof(va))) {
            if (bad < 4)
                printf("  match #%d: flags 0x%x / 0x%x, value %g / %g\n", i, a.flags, b.flags, a.value, b.value);
            bad++;
        }
    }
    return line("inpMatch 0x4910e0", calls, bad);
}

/* 0x4f3220's helpers, patched */
static unsigned char s_obj[3][0x200], s_car[0x6000];
static int s_sens1, s_sens2;
static void *__cdecl fakePlayerCar(int player) { return player == 0 ? s_obj[0] : player == 1 ? s_obj[1] : NULL; }
static int __cdecl fakeCfgInt(int a, const char *sect, const char *key, int *out)
{
    (void)a;
    (void)sect;
    *out = !strcmp(key, "Joy1Sens") ? s_sens1 : !strcmp(key, "Joy2Sens") ? s_sens2 : 0;
    return 1;
}

static int testCtrlValue(int iters)
{
    typedef double (__cdecl *f_val)(void *obj, int action);
    unsigned char saved1[5], saved2[5];
    long calls = 0, bad = 0, dbl = 0;
    int i, n = iters > 50000 ? 50000 : iters;
    patchJmp(0x4870c0, (const void *)fakePlayerCar, saved1);
    patchJmp(0x404770, (const void *)fakeCfgInt, saved2);
    for (i = 0; i < 3; i++)
        *(unsigned char **)(s_obj[i] + 0xe8) = s_car;
    for (i = 0; i < n; i++) {
        int who = irand(0, 2), action = irand(0, 9), sens;
        float value = rnd() % 7 == 0 ? (float)irand(-1, 2) : frand(-0.3f, 1.3f), ang = frand(5.0f, 45.0f);
        unsigned flags = rnd() & 0xf;
        double a, b;
        float fa, fb;
        s_sens1 = rnd() % 5 == 0 ? irand(-20, 150) : irand(0, 10) * 10;
        s_sens2 = irand(0, 100);
        sens = who == 0 ? s_sens1 : who == 1 ? s_sens2 : 50;
        *(float *)(s_car + 0x5750 + action * 8) = value;
        *(unsigned *)(s_car + 0x574c + action * 8) = flags;
        a = ORIG_FN(f_val, 0x4f3220)(s_obj[who], action);
        b = carCtrlValue(value, flags, sens);
        calls++;
        if (a != b)
            dbl++;
        fa = (float)(a * ang);
        fb = (float)(b * ang);
        if ((float)a != (float)b || fa != fb) {
            if (bad < 4)
                printf("  ctrl value %g flags %u sens %d: %.9g / %.9g\n", value, flags, sens, a, b);
            bad++;
        }
    }
    unpatch(0x404770, saved2);
    unpatch(0x4870c0, saved1);
    if (dbl)
        printf("  (carCtrlValue: %ld of %ld differ in the double's last bits, the floats agree)\n", dbl, calls);
    return line("carCtrlValue 4f3220", calls, bad);
}

/* ---- the gamepad reports (made-up) ---- */
static int approx(float a, float b) { return fabsf(a - b) < 0.01f; }

static int testHid(void)
{
    unsigned char r[80], out[128];
    PADSTATE s;
    PADOUT o;
    INPJOYSTATE js;
    INPDEV d;
    long calls = 0, bad = 0;
    int len;
    unsigned crc;
    static const unsigned char hdr = 0xa2;
    /* the CRC-32 check value */
    calls++;
    if (infCrc32(0, "123456789", 9) != 0xcbf43926u)
        bad++;
    /* DS4 USB: LX 255 (right), LY 0 (up), RX 128, RY 128, hat 2 (right) + Cross + Triangle, L1 + Options, PS,
     * L2 255, R2 0 */
    memset(r, 0, sizeof(r));
    r[0] = 0x01, r[1] = 255, r[2] = 0, r[3] = 128, r[4] = 128, r[5] = 0x02 | 0x20 | 0x80, r[6] = 0x01 | 0x20, r[7] = 0x01;
    r[8] = 255, r[9] = 0;
    calls++;
    if (!padHidParse(PADHID_DS4, 0, r, 64, &s) || !approx(s.lx, 1.0f) || !approx(s.ly, -1.0f) || !approx(s.rx, 0.0f) ||
        s.dpad != 2 || s.buttons != (PADB_A | PADB_Y | PADB_LB | PADB_START | PADB_GUIDE) || !approx(s.lt, 1.0f) ||
        !approx(s.rt, 0.0f))
        bad++, printf("  DS4 USB report\n");
    /* DS4 Bluetooth 0x11: the same from byte 3, hat 8 (none), Circle, R2 128 */
    memset(r, 0, sizeof(r));
    r[0] = 0x11, r[1] = 0xc0, r[3] = 0, r[4] = 255, r[5] = 128, r[6] = 128, r[7] = 0x08 | 0x40, r[11] = 128;
    calls++;
    if (!padHidParse(PADHID_DS4, 1, r, 78, &s) || !approx(s.lx, -1.0f) || !approx(s.ly, 1.0f) || s.dpad != -1 ||
        s.buttons != PADB_B || !approx(s.rt, 0.502f))
        bad++, printf("  DS4 Bluetooth report\n");
    /* DS4 over Bluetooth before the full mode (the reduced 0x01, as USB's) and a USB sample with the right stick and
     * both triggers half way (user report 2026-11-15: the DS4's sticks / triggers - the parser was right, the race's
     * bindings only took slot 0's pad) */
    memset(r, 0, sizeof(r));
    r[0] = 0x01, r[1] = 128, r[2] = 128, r[3] = 0, r[4] = 255, r[5] = 0x08, r[7] = 0xfc, r[8] = 64, r[9] = 192;
    /* (r[7]'s upper six bits: the DS4's report counter, no buttons) */
    calls++;
    if (!padHidParse(PADHID_DS4, 1, r, 10, &s) || !approx(s.rx, -1.0f) || !approx(s.ry, 1.0f) || s.dpad != -1 ||
        s.buttons || !approx(s.lt, 64.0f / 255.0f) || !approx(s.rt, 192.0f / 255.0f) ||
        !padHidParse(PADHID_DS4, 0, r, 64, &s) || !approx(s.rt, 192.0f / 255.0f))
        bad++, printf("  DS4 reduced / triggers report\n");
    /* DualSense USB: LX 128, LY 128, RX 0, RY 255, L2 0, R2 255, counter, hat 6 (left) + Square, R1 + Create, Mute */
    memset(r, 0, sizeof(r));
    r[0] = 0x01, r[1] = 128, r[2] = 128, r[3] = 0, r[4] = 255, r[5] = 0, r[6] = 255, r[7] = 0x33, r[8] = 0x06 | 0x10;
    r[9] = 0x02 | 0x10, r[10] = 0x04;
    calls++;
    if (!padHidParse(PADHID_DUALSENSE, 0, r, 64, &s) || !approx(s.lx, 0.0f) || !approx(s.rx, -1.0f) ||
        !approx(s.ry, 1.0f) || !approx(s.rt, 1.0f) || !approx(s.lt, 0.0f) || s.dpad != 6 ||
        s.buttons != (PADB_X | PADB_RB | PADB_BACK | PADB_MUTE))
        bad++, printf("  DualSense USB report\n");
    /* DualSense Bluetooth 0x31: from byte 2 */
    memset(r, 0, sizeof(r));
    r[0] = 0x31, r[1] = 0x10, r[2] = 200, r[3] = 128, r[4] = 128, r[5] = 128, r[6] = 77, r[7] = 0, r[9] = 0x00 | 0x20;
    r[10] = 0x40;
    calls++;
    if (!padHidParse(PADHID_DUALSENSE, 1, r, 78, &s) || !approx(s.lx, 72.0f / 127.0f) || !approx(s.lt, 77.0f / 255.0f) ||
        s.dpad != 0 || s.buttons != (PADB_A | PADB_LS))
        bad++, printf("  DualSense Bluetooth report\n");
    /* DualSense Bluetooth's simple 0x01: the DS4's layout */
    memset(r, 0, sizeof(r));
    r[0] = 0x01, r[1] = 128, r[2] = 128, r[3] = 128, r[4] = 128, r[5] = 0x08 | 0x80, r[8] = 10, r[9] = 20;
    calls++;
    if (!padHidParse(PADHID_DUALSENSE, 1, r, 78, &s) || s.buttons != PADB_Y || s.dpad != -1 ||
        !approx(s.lt, 10.0f / 255.0f) || !approx(s.rt, 20.0f / 255.0f))
        bad++, printf("  DualSense Bluetooth simple report\n");
    /* a report of another id */
    r[0] = 0x05;
    calls++;
    if (padHidParse(PADHID_DUALSENSE, 0, r, 64, &s) || padHidParse(PADHID_DS4, 0, r, 64, &s))
        bad++, printf("  foreign report taken\n");
    /* the output reports */
    memset(&o, 0, sizeof(o));
    o.low = 1.0f, o.high = 0.5f, o.r = 10, o.g = 20, o.b = 30, o.light = 1, o.triggers = 1, o.first = 1;
    o.trigR[0] = 0x01, o.trigR[1] = 0x30, o.trigR[2] = 0x50, o.trigL[0] = 0x01, o.trigL[1] = 0x20, o.trigL[2] = 0xc0;
    o.playerLeds = 0x04;
    len = padHidOutput(PADHID_DS4, 0, &o, 0, out, 32);
    calls++;
    if (len != 32 || out[0] != 0x05 || out[1] != 0x07 || out[4] != 128 || out[5] != 255 || out[6] != 10 ||
        out[8] != 30)
        bad++, printf("  DS4 USB output\n");
    len = padHidOutput(PADHID_DS4, 1, &o, 0, out, 78);
    crc = infCrc32(infCrc32(0, &hdr, 1), out, 74);
    calls++;
    if (len != 78 || out[0] != 0x11 || out[1] != 0xc4 || out[3] != 0x07 || out[6] != 128 || out[7] != 255 ||
        out[8] != 10 || out[10] != 30 || *(unsigned *)(out + 74) != crc)
        bad++, printf("  DS4 Bluetooth output\n");
    len = padHidOutput(PADHID_DUALSENSE, 0, &o, 0, out, 48);
    calls++;
    if (len != 48 || out[0] != 0x02 || out[1] != 0x0f || out[2] != 0x14 || out[3] != 128 || out[4] != 255 ||
        out[11] != 0x01 || out[12] != 0x30 || out[13] != 0x50 || out[22] != 0x01 || out[24] != 0xc0 ||
        out[39] != 0x02 || out[42] != 0x02 || out[44] != 0x04 || out[45] != 10 || out[46] != 20 || out[47] != 30)
        bad++, printf("  DualSense USB output\n");
    len = padHidOutput(PADHID_DUALSENSE, 1, &o, 3, out, 78);
    crc = infCrc32(infCrc32(0, &hdr, 1), out, 74);
    calls++;
    if (len != 78 || out[0] != 0x31 || out[1] != 0x30 || out[2] != 0x10 || out[3] != 0x0f || out[5] != 128 ||
        out[13] != 0x01 || out[47] != 10 || out[49] != 30 || *(unsigned *)(out + 74) != crc)
        bad++, printf("  DualSense Bluetooth output\n");
    {   /* the reset report (padHidResetOutput, the quit): every byte against the expected report */
        unsigned char want[78];
        int k;
        memset(want, 0, sizeof(want));                  /* DS4 USB 0x05: flags 7, motors 0, R G B 0 0 64 */
        want[0] = 0x05, want[1] = 0x07, want[2] = 0x04, want[8] = 0x40;
        len = padHidResetOutput(PADHID_DS4, 0, 0, out, 32);
        calls++;
        if (len != 32 || memcmp(out, want, 32))
            bad++, printf("  DS4 USB reset\n");
        memset(want, 0, sizeof(want));                  /* DS4 Bluetooth 0x11: the same from byte 3, the CRC */
        want[0] = 0x11, want[1] = 0xc4, want[3] = 0x07, want[10] = 0x40;
        crc = infCrc32(infCrc32(0, &hdr, 1), want, 74);
        want[74] = (unsigned char)crc, want[75] = (unsigned char)(crc >> 8), want[76] = (unsigned char)(crc >> 16);
        want[77] = (unsigned char)(crc >> 24);
        len = padHidResetOutput(PADHID_DS4, 1, 0, out, 78);
        calls++;
        if (len != 78 || memcmp(out, want, 78))
            bad++, printf("  DS4 Bluetooth reset\n");
        /* DualSense USB 0x02: flags 0 0x0f (vibration, haptics select, both triggers), flags 1 0x14 (light bar,
         * player LEDs), motors 0, both trigger effects 0x05, player LEDs 0, R G B 0 0 128 */
        memset(want, 0, sizeof(want));
        want[0] = 0x02, want[1] = 0x0f, want[2] = 0x14, want[11] = 0x05, want[22] = 0x05, want[47] = 0x80;
        len = padHidResetOutput(PADHID_DUALSENSE, 0, 0, out, 48);
        calls++;
        if (len != 48 || memcmp(out, want, 48))
            bad++, printf("  DualSense USB reset\n");
        memset(want, 0, sizeof(want));                  /* DualSense Bluetooth 0x31 (sequence 3): from byte 3, CRC */
        want[0] = 0x31, want[1] = 0x30, want[2] = 0x10, want[3] = 0x0f, want[4] = 0x14, want[13] = 0x05;
        want[24] = 0x05, want[49] = 0x80;
        crc = infCrc32(infCrc32(0, &hdr, 1), want, 74);
        for (k = 0; k < 4; k++)
            want[74 + k] = (unsigned char)(crc >> (8 * k));
        len = padHidResetOutput(PADHID_DUALSENSE, 1, 3, out, 78);
        calls++;
        if (len != 78 || memcmp(out, want, 78))
            bad++, printf("  DualSense Bluetooth reset\n");
    }
    {   /* the haptics report 0x32 (the layout after SAxense): every byte of a 547-byte report. Its CRC at 138: the
         * report is 142 bytes with the id (this check had 137 as the code did until 2026-12-29) */
        static unsigned char big[547], wantBig[547];
        signed char pcm[64];
        int k;
        for (k = 0; k < 64; k++)
            pcm[k] = (signed char)(k * 3 - 90);
        memset(wantBig, 0, sizeof(wantBig));
        wantBig[0] = 0x32, wantBig[2] = 0x91, wantBig[3] = 7, wantBig[4] = 0xfe, wantBig[9] = 0xff, wantBig[10] = 0x2a;
        wantBig[11] = 0x92, wantBig[12] = 64;
        memcpy(wantBig + 13, pcm, 64);
        crc = infCrc32(infCrc32(0, &hdr, 1), wantBig, 138);
        for (k = 0; k < 4; k++)
            wantBig[138 + k] = (unsigned char)(crc >> (8 * k));
        len = padHidHapticsReport(0x2a, pcm, big, 547);
        calls++;
        if (len != 547 || memcmp(big, wantBig, 547) || padHidHapticsReport(0, pcm, big, 141))
            bad++, printf("  DualSense haptics report\n");
    }
    calls++;
    if (padHidOutput(PADHID_DUALSENSE, 1, &o, 0, out, 64) || padHidKind(0x054c, 0x0ce6) != PADHID_DUALSENSE ||
        padHidKind(0x054c, 0x09cc) != PADHID_DS4 || padHidKind(0x045e, 0x028e))
        bad++, printf("  output size / pad kinds\n");
    /* padToJoyState: the dead zone as DirectInput's, the D-pad, the buttons; then the original's key codes */
    memset(&s, 0, sizeof(s));
    s.lx = 0.05f, s.ly = -0.5f, s.rx = 1.0f, s.rt = 0.75f, s.lt = 0.05f, s.dpad = 2, s.buttons = PADB_A | PADB_START;
    padToJoyState(&s, 0.125f, &js);
    calls++;
    if (js.lX != 0 || js.lY != -4286 || js.lRx != 10000 || js.slider[1] != 7222 || js.slider[0] != 0 ||
        js.pov[0] != 9000 || js.pov[1] != 0xffffffffu || js.button[0] != 0x80 || js.button[7] != 0x80 ||
        js.button[1])
        bad++, printf("  padToJoyState: %ld %ld %ld %ld %ld %lu\n", js.lX, js.lY, js.lRx, js.slider[1], js.slider[0],
                      js.pov[0]);
    memset(&d, 0, sizeof(d));
    joyFrame(&d, &js, JOYREAD_OK);
    calls++;
    if (d.cur[0x19] < 0.42f || d.cur[0x19] > 0.43f || d.cur[0x1a] != 0.0f || d.cur[0x28] != 1.0f ||
        d.cur[0x2c] != 1.0f || d.cur[0x2b] != 0.0f || d.cur[0x2d] != 0.0f || d.cur[0x2a] < 0.72f || d.cur[1] != 1.0f ||
        d.cur[8] != 1.0f || d.cur[2] != 0.0f || d.cur[0x17] != 0.0f || d.cur[0x18] != 0.0f)
        bad++, printf("  pad -> joystick keys\n");
    return line("padHid reports", calls, bad);
}


/* ---- the Customize controls page's helpers: 0x490890, 0x490900, 0x49b540, 0x49caa0 ---- */
static char s_nameBuf[4][32];
static int s_nameN;
static const char *__fastcall fakeKeyName(void *self, void *edx, int key)
{
    char *b = s_nameBuf[s_nameN++ & 3];
    (void)edx;
    sprintf(b, "%c%x", ((unsigned char *)self)[4] ? ((unsigned char *)self)[4] : '?', key);
    return b;
}
static void *s_nameVtbl[64];
static const char *myKeyName(INPDEV *d, int key)
{
    return fakeKeyName(d, NULL, key);
}
static int __fastcall fakeNKeys(void *self, void *edx) { (void)edx; return ((int *)self)[2]; }
static float *__fastcall fakeValues(void *self, void *edx) { (void)edx; return (float *)((int *)self + 4); }

static void randBind(INPBIND *b, void **devs)
{
    static const int keys[] = {0x3a, 0x45, 0x46, 0x48, 0x4a, 0x4d, 0x39, 0x1f, 0x54, 2, 0x17, 0x2b};
    int k;
    b->count = rnd() % 5 == 0 ? irand(-1, 4) : irand(0, 3);
    for (k = 0; k < 3; k++)
        b->key[k] = rnd() % 2 ? keys[irand(0, 11)] : irand(0, 0x68);
    b->type = rnd() % 6 == 0 ? irand(-1, 5) : irand(1, 3);
    b->dev = rnd() % 3 == 0 ? NULL : (INPDEV *)devs[irand(0, 1)];
}

static int testBindings(int iters)
{
    typedef char (__fastcall *f_conf)(const INPBIND *a, void *edx, const INPBIND *b);
    typedef const char *(__fastcall *f_text)(const INPBIND *b, void *edx, void *mgr, int sep);
    typedef void (__fastcall *f_coll)(void *mgr, void *edx, void *dev, int *count, int *keys, int first);
    typedef void (__fastcall *f_rest)(void *kbd, void *edx);
    static int devA[0x100], devB[0x100], kbdObj[0x100], holder[16], mgr[32];
    static unsigned char kbd[0x910];
    void *devs[2];
    long cc = 0, bc = 0, ct = 0, bt = 0, cl = 0, bl = 0, cr = 0, br = 0;
    int i, n = iters > 20000 ? 20000 : iters;
    s_nameVtbl[0x38 / 4] = (void *)fakeKeyName;
    s_nameVtbl[0x28 / 4] = (void *)fakeNKeys;
    s_nameVtbl[0x2c / 4] = (void *)fakeValues;
    devA[0] = (int)(uintptr_t)s_nameVtbl;
    devA[1] = 'A';
    devB[0] = (int)(uintptr_t)s_nameVtbl;
    devB[1] = 'B';
    kbdObj[0] = (int)(uintptr_t)s_nameVtbl;
    kbdObj[1] = 'K';
    holder[0x14 / 4] = (int)(uintptr_t)kbdObj;
    mgr[0x2c / 4] = (int)(uintptr_t)holder;
    devs[0] = devA;
    devs[1] = devB;
    for (i = 0; i < n; i++) {
        INPBIND a, b;
        char o[0x200], m[0x200];
        int sep = rnd() % 4 == 0 ? ' ' : '+', withKbd = rnd() % 4 != 0;
        memset(&a, 0, sizeof(a));
        memset(&b, 0, sizeof(b));
        randBind(&a, devs);
        randBind(&b, devs);
        if (rnd() % 3 == 0) {
            b.type = a.type;
            b.key[irand(0, 2)] = a.key[irand(0, 2)];
        }
        cc++;
        {
            const INPBIND *bp = rnd() % 20 ? &b : NULL;
            if ((ORIG_FN(f_conf, 0x490890)(&a, NULL, bp) != 0) != (inpBindConflict(&a, bp) != 0))
                bc++;
        }
        if (a.count > 3)
            a.count = 3;
        mgr[0x2c / 4] = withKbd ? (int)(uintptr_t)holder : 0;
        strcpy(o, ORIG_FN(f_text, 0x490900)(&a, NULL, mgr, sep));
        strcpy(m, inpBindText(&a, withKbd ? (INPDEV *)kbdObj : NULL, (char)sep, myKeyName));
        ct++;
        if (strcmp(o, m)) {
            if (bt < 4)
                printf("  text #%d: '%s' / '%s'\n", i, o, m);
            bt++;
        }
    }
    for (i = 0; i < n; i++) {
        int k, nk = irand(0, 40), first = rnd() % 2 ? 0 : irand(1, 40), co = irand(0, 3), cm = co, ko[3] = {0},
               km[3] = {0};
        void *dev = devs[irand(0, 1)];
        int *d = (int *)dev;
        d[2] = nk;
        for (k = 0; k < 64; k++)
            ((float *)(d + 4))[k] = rnd() % 3 ? 0.0f : rnd() % 4 == 0 ? 0.5f : frand(0.0f, 1.0f);
        mgr[0x3c / 4] = (int)(uintptr_t)devs[irand(0, 1)];
        mgr[0x40 / 4] = irand(0, 3);
        ORIG_FN(f_coll, 0x49b540)(mgr, NULL, dev, &co, ko, first);
        inpCollectKeys((INPDEV *)dev, (const float *)(d + 4), nk, &cm, km, first, (INPDEV *)(uintptr_t)mgr[0x3c / 4],
                       mgr[0x40 / 4]);
        cl++;
        if (co != cm || memcmp(ko, km, sizeof(ko)))
            bl++;
    }
    for (i = 0; i < n / 10; i++) {
        INPDEV kd;
        int k;
        memset(kbd, 0, sizeof(kbd));
        memset(&kd, 0, sizeof(kd));
        for (k = 0; k < INP_MAXKEYS; k++) {
            float v = rnd() % 3 ? 0.0f : rnd() % 2 ? 1.0f : rnd() % 2 ? 1e-6f : 9e-7f;
            ((float *)(kbd + 0x41c))[k] = v;
            kd.cur[k] = v;
        }
        ORIG_FN(f_rest, 0x49caa0)(kbd, NULL);
        kbdRestCapture(&kd);
        cr++;
        if (*(int *)(kbd + 0x908) != kd.nRest || memcmp(kbd + 0x764, kd.rest, INP_MAXKEYS * sizeof(float)))
            br++;
    }
    return line("bindConflict 490890", cc, bc) + line("bindText 0x490900", ct, bt) + line("collect 0x49b540", cl, bl) +
           line("kbdRest 0x49caa0", cr, br);
}

int test_inp(int iters)
{
    int fails = 0;
    fails += testJoyFrame(iters);
    fails += testKeyFlags(iters);
    fails += testDeadZone();
    fails += testMatch(iters);
    fails += testCtrlValue(iters);
    fails += testHid();
    fails += testBindings(iters);
    return fails;
}
