/* Modern ([Controls] PadCamera, not in the original; added 2026-11-15, the user's wish): in a race the pad's right
 * stick swings the race camera around the car, as in modern racing games. The original has no free camera at all:
 * '$CAR' 0x66 (0x4fc70f) runs the follow step 0x500910 and the write 0x5008d0 with its adjust callback 0x5012f0
 * (src\game\carcam.c); this file only turns that camera's result.
 *
 *  - Stick X: an offset that follows the stick's position (smoothed): full left = PadCameraYaw degrees to the car's
 *    left (180: in front of it, looking at its nose), full right the same to the right. Stick Y: the elevation about
 *    the car, up to 20 degrees lower / 45 higher (stick up lowers the camera, PadCameraInvertY=1 the other way), the
 *    elevation kept between 3 and 72 degrees (never further than where the original camera already is). Let go:
 *    the camera swings back behind the car in about PadCameraReturn seconds and is then exactly the original's.
 *  - R3 (the right stick's click) held: look back (the camera in front of the car), at once, back at once.
 *  - The turn is made before the original's adjust callback (carcam.c carCamAdjust): its line of sight raise (CDT),
 *    its water lift and VisTurn act on the turned camera as they do on the original's. After it, while turned, the
 *    camera is pulled in front of the level's faces between the car and it (the original's own test, 0x456260 with
 *    flags 4, from the car's position + 0.15) and kept 0.12 over the ground under it (a vertical ray), faded in over
 *    the first 10 degrees of the turn so nothing jumps. The original itself does neither (its camera stays behind
 *    the car at its distance and only rises while the car is hidden).
 *  - Off: PadCamera=0; in VR (a session runs, vrRunning) unless VrPadCamera=1 (the head looks around; and the two stick clicks recentre, R3 is
 *    not read while the left stick's click is held); while paused (PauseFreeze: the offset stands; the gmp idle
 *    sends no 0x66 anyway); without a pad; when the player's own bindings use the right stick (or R3 for look back).
 *    The scripted cameras (the level scripts' SetCamera / TranslateCamera, the countdown fly-bys, ChampionshipWin)
 *    run while no car owns the view, so this code is not reached; a new owner of the view (GMP_SET_FOCUS) or a
 *    camera reset starts from behind the car again.
 *
 * MouseCamera (modern, [Controls] MouseCamera, added 2026-11-15, the user's wish): the mouse drives the same orbit of
 * player 1's view for keyboard players. The relative motion comes from raw input (WM_INPUT, gmwin.c), so the cursor
 * never stops at the screen's edge; it is read only while captured: the race view runs (padCamFrame was called for
 * player 0 this frame: a car owns the view, so no scripted camera), the window is in front, the gmp is not idle (no
 * pause menu / quick pause), the results page is not up and no VR session runs. While captured the cursor is hidden
 * and clipped to the window (mouseCamFrameEnd), otherwise the mouse is the menus' as before. The motion adds to an
 * offset (yaw within +-180, the stick's pitch limits) that the smoothing follows like a held stick; after
 * MouseCameraReturnDelay seconds without motion the target is 0 and the camera swings back at PadCameraReturn's pace.
 * Stick and mouse: the one used last wins (a deflected stick takes over and the mouse offset continues from where
 * the stick left it). Whose view (pickPlayer, once a frame): player 1's in a one-player race; in the split screen
 * (modes 9 / 10) the player who drives with the keyboard - the device that produced the player's race actions last
 * within 10 s (gminput.c inpRecentDevice), or without recent input the race map's keyboard bindings unless the player
 * has a pad of its own (SplitInput padpad) - player 1's when both do (logged), nobody's when both drive with pads;
 * with SplitInput=kbpad or two keyboards always player 1's. Test aids
 * (default off): RCCARSRE_MOUSEFAKE=<dx>,<dy> (a mouse moving every frame, captured without touching the real
 * cursor), RCCARSRE_INPUTDEV=<p1><p2> (k / p / -: the device each player drove with last). With the developer mode's noclip (src\modern\devmode.c) the mouse steers the flight instead.
 *
 * Test aid (rebuild only, default off): RCCARSRE_PADCAM=<yaw>,<pitch>[;<yaw>,<pitch> ...] takes the orbit's targets
 * from the list instead of the stick (each for 3 s of game time, the last one stays; the smoothing as the stick's),
 * with or without a pad. */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "modern.h"
#include "gamepad.h"
#include "gminput.h"
#include "collide.h"
#include "r3dscene.h"
#include "vr.h"
#include "padcam.h"
#include "racelogic.h"
#include "devmode.h"
#include "players.h"

#define PC_PITCH_UP     45.0f       /* degrees higher at full stick */
#define PC_PITCH_DOWN   20.0f       /* degrees lower at full stick */
#define PC_ELEV_MIN     3.0f        /* the elevation's limits about the car (degrees) */
#define PC_ELEV_MAX     72.0f
#define PC_FOLLOW_TAU   0.08f       /* seconds: the time constant towards the stick at PadCameraSpeed 1 */
#define PC_FIX_FADE     10.0f       /* degrees of turn over which the wall / ground fix fades in */
#define PC_TEST_STEP    3.0f        /* seconds per entry of RCCARSRE_PADCAM */
#define PC_MAX_TEST     16

typedef struct PADCAMSTATE {
    float yaw, pitch;               /* the smoothed offsets (degrees) */
    int lookBack;                   /* R3 held */
    int noted;                      /* the "stick bound" note logged */
} PADCAMSTATE;

static PADCAMSTATE s_pc[2];

/* MouseCamera */
#define MC_DEG_PER_COUNT 0.15f      /* degrees per raw mouse count at MouseCameraSensitivity 1 */
static volatile LONG s_mDx, s_mDy;  /* raw motion since the last read (counts) */
static float s_mYaw, s_mPitch;      /* the mouse's offset targets (degrees) */
static double s_mIdle = 1e9;        /* seconds since the last motion (game frames' dt) */
static int s_mUsed;                 /* padCamFrame ran for the mouse's player in this frame */
static int s_mPlayer;               /* the player whose view the mouse orbits (-1: nobody, both on pads) */
static int s_fakeInit, s_fakeMouse, s_fakeDx, s_fakeDy;    /* RCCARSRE_MOUSEFAKE */
static char s_fakeDev[2];           /* RCCARSRE_INPUTDEV: 'k' keyboard, 'p' pad, 0 the real input */
static int s_mCaptured;             /* the cursor is hidden and clipped, the motion is read */
static int s_mRegistered;
static int s_testInit, s_testN, s_testIdx = -1;
static float s_testYaw[PC_MAX_TEST], s_testPitch[PC_MAX_TEST], s_testTime;

static void testParse(void)
{
    const char *e = getenv("RCCARSRE_PADCAM");
    s_testInit = 1;
    while (e && *e && s_testN < PC_MAX_TEST) {
        char *end;
        float y = (float)strtod(e, &end), p = 0.0f;
        if (end == e)
            break;
        e = end;
        if (*e == ',') {
            p = (float)strtod(e + 1, &end);
            e = end;
        }
        s_testYaw[s_testN] = y;
        s_testPitch[s_testN++] = p;
        while (*e == ';' || *e == ' ')
            e++;
    }
    if (s_testN)
        logMsg("PADCAM: test aid RCCARSRE_PADCAM: %i orbit targets, %.0f s each", s_testN, (double)PC_TEST_STEP);
}

void padCamReset(int player)
{
    if (player < 0 || player > 1)
        return;
    s_pc[player].yaw = s_pc[player].pitch = 0.0f;
    s_pc[player].lookBack = 0;
    if (player == 0)
        s_testTime = 0.0f, s_testIdx = -1;
    if (player == s_mPlayer) {
        s_mYaw = s_mPitch = 0.0f;
        s_mIdle = 1e9;
    }
}

/* ---- MouseCamera's input and capture (modern) ---- */

/* WM_INPUT (gmwin.c): a mouse's relative motion; kept only while captured */
void mouseCamRawInput(LPARAM lp)
{
#ifdef _WIN32
    RAWINPUT ri;
    UINT size = sizeof(ri);
    if (!s_mCaptured)
        return;
    if (GetRawInputData((HRAWINPUT)lp, RID_INPUT, &ri, &size, sizeof(RAWINPUTHEADER)) == (UINT)-1)
        return;
    if (ri.header.dwType != RIM_TYPEMOUSE || (ri.data.mouse.usFlags & MOUSE_MOVE_ABSOLUTE))
        return;
    InterlockedExchangeAdd(&s_mDx, ri.data.mouse.lLastX);
    InterlockedExchangeAdd(&s_mDy, ri.data.mouse.lLastY);
#else
    (void)lp;
#endif
}

/* (Linux) the relative motion of SDL's relative mouse mode (plat_sdl.c); kept only while captured */
void mouseCamMotion(int dx, int dy)
{
    if (!s_mCaptured)
        return;
    InterlockedExchangeAdd(&s_mDx, dx);
    InterlockedExchangeAdd(&s_mDy, dy);
}

/* test aids (rebuild only, default off): RCCARSRE_MOUSEFAKE=<dx>,<dy> is a mouse moving that many counts every
 * frame (captured without the window in front, the real cursor left alone); RCCARSRE_INPUTDEV=<p1><p2> with k / p / -
 * fakes which device each player drove with last (k keyboard, p pad, - the real input), e.g. "pk" */
static void fakeParse(void)
{
    const char *e = getenv("RCCARSRE_MOUSEFAKE"), *d = getenv("RCCARSRE_INPUTDEV");
    s_fakeInit = 1;
    if (e && *e) {
        s_fakeMouse = 1;
        s_fakeDx = atoi(e);
        e = strchr(e, ',');
        s_fakeDy = e ? atoi(e + 1) : 0;
        logMsg("MOUSECAM: test aid RCCARSRE_MOUSEFAKE: %i, %i counts a frame", s_fakeDx, s_fakeDy);
    }
    if (d && *d) {
        s_fakeDev[0] = d[0] == 'k' || d[0] == 'p' ? d[0] : 0;
        s_fakeDev[1] = d[0] && (d[1] == 'k' || d[1] == 'p') ? d[1] : 0;
        logMsg("MOUSECAM: test aid RCCARSRE_INPUTDEV: player 1 %c, player 2 %c", s_fakeDev[0] ? s_fakeDev[0] : '-',
               s_fakeDev[1] ? s_fakeDev[1] : '-');
    }
}

/* the motion since the last call; 0 when there was none */
int mouseCamTake(int *dx, int *dy)
{
    if (s_fakeMouse && s_mCaptured) {
        *dx = s_fakeDx, *dy = s_fakeDy;
        return *dx || *dy;
    }
    *dx = (int)InterlockedExchange(&s_mDx, 0);
    *dy = (int)InterlockedExchange(&s_mDy, 0);
    return *dx || *dy;
}

int mouseCamCaptured(void)
{
    return s_mCaptured;
}

static void clipToWindow(void)
{
#ifdef _WIN32
    RECT r;
    POINT a, b;
    if (!GetClientRect(g_hWnd, &r))
        return;
    a.x = r.left, a.y = r.top, b.x = r.right, b.y = r.bottom;
    ClientToScreen(g_hWnd, &a);
    ClientToScreen(g_hWnd, &b);
    r.left = a.x, r.top = a.y, r.right = b.x, r.bottom = b.y;
    ClipCursor(&r);
#endif
}

/* a player drives with the keyboard: the device of the last race actions within 10 s; with none, the race map's
 * keyboard bindings, unless the player has a pad of its own (SplitPads) */
static int usesKeyboard(int player)
{
    int d;
    if (s_fakeDev[player])
        return s_fakeDev[player] == 'k';
    d = inpRecentDevice(player, 10000);
    if (d)
        return d == INPDEV_KEYBOARD;
    return inpMapHasKeyboard(player) && !(g_modern.splitPads && g_modern.gamepad && padConnected(modernPadSlot(player)));
}

/* the mouse's player: player 1 alone; in the split screen (modes 9 / 10) the one who drives with the keyboard
 * (both: player 1, logged), nobody when both drive with pads */
static int pickPlayer(void)
{
    static int logged = -2;
    int mode = gsGetMode(), k0, k1, p;
    if (mode != 9 && mode != 10)
        return 0;
    if (g_modern.splitInput == SPLITIN_KBPAD || inpSplitKeyboards() >= 2)
        return 0;                   /* (SplitInput kbpad / two keyboards: the mouse is player 1's) */
    k0 = usesKeyboard(0);
    k1 = usesKeyboard(1);
    p = k0 ? 0 : k1 ? 1 : -1;
    if (p != logged || (k0 && k1 && logged != 2)) {
        if (k0 && k1)
            logMsg("MOUSECAM: split screen: both players drive with the keyboard: the mouse is player 1's");
        else if (p < 0)
            logMsg("MOUSECAM: split screen: both players drive with pads: the mouse turns no camera");
        else
            logMsg("MOUSECAM: split screen: player %i drives with the keyboard: the mouse turns view %i", p + 1, p);
        logged = k0 && k1 ? 2 : p;
    }
    return p;
}

/* once a frame after the views (gmwin.c gmFrameTick): capture while the race view runs in front, release otherwise */
void mouseCamFrameEnd(void)
{
    int want, p;
    if (!s_fakeInit)
        fakeParse();
    want = s_mUsed && g_hWnd && (s_fakeMouse || platIsForeground()) && !gmpIsGMPIdle() &&
           !resultsShowing() && !(g_modern.vr && vrRunning());
    s_mUsed = 0;
    p = pickPlayer();
    if (p != s_mPlayer) {           /* (another player's view: the offset starts from that view's own) */
        s_mPlayer = p;
        s_mYaw = s_mPitch = 0.0f;
        s_mIdle = 1e9;
    }
    if (s_fakeMouse) {              /* (the test aid: the real cursor is left alone) */
        if (want != s_mCaptured)
            logLevel(5, "MOUSECAM: %s (RCCARSRE_MOUSEFAKE)\n", want ? "captured" : "released");
        s_mCaptured = want;
        return;
    }
    if (want && !s_mRegistered) {
#ifdef _WIN32
        RAWINPUTDEVICE d;
        d.usUsagePage = 1;          /* generic desktop */
        d.usUsage = 2;              /* mouse; no RIDEV_NOLEGACY: the menus keep their window messages */
        d.dwFlags = 0;
        d.hwndTarget = g_hWnd;
        s_mRegistered = RegisterRawInputDevices(&d, 1, sizeof(d)) ? 1 : -1;
        logMsg("MOUSECAM: raw mouse input %s", s_mRegistered > 0 ? "registered" : "could not be registered");
#else
        s_mRegistered = 1;          /* (Linux: SDL's relative mouse mode) */
#endif
    }
    if (s_mRegistered < 0)
        want = 0;
    if (want == s_mCaptured) {
        if (want)
            clipToWindow();         /* (the window may have moved) */
        return;
    }
    s_mCaptured = want;
    InterlockedExchange(&s_mDx, 0);
    InterlockedExchange(&s_mDy, 0);
    if (want) {
#ifdef _WIN32
        clipToWindow();
        ShowCursor(FALSE);
#else
        platRelativeMouse(1);
#endif
        logLevel(5, "MOUSECAM: captured (cursor hidden)\n");
    } else {
#ifdef _WIN32
        ClipCursor(NULL);
        ShowCursor(TRUE);
#else
        platRelativeMouse(0);
#endif
        logLevel(5, "MOUSECAM: released\n");
    }
}

static float approach(float cur, float target, float dt, float tau)
{
    if (tau <= 1e-4f)
        return target;
    return cur + (target - cur) * (1.0f - expf(-dt / tau));
}

int padCamFrame(int player, float dt, PADCAMVIEW *o)
{
    PADCAMSTATE *s;
    float sx = 0.0f, sy = 0.0f, yawT, pitchT, tau, yaw, a;
    int active, free, test, vrOn, padOn, mouseOn;
    memset(o, 0, sizeof(*o));
    if (player < 0 || player > 1)
        return 0;
    vrOn = g_modern.vr && vrRunning();
    padOn = g_modern.padCamera && !(vrOn && !g_modern.vrPadCamera);
    mouseOn = player == s_mPlayer && g_modern.mouseCamera && !vrOn && !(player == 0 && devMouseTaken());
    if (!vrOn && (mouseOn || (player == 0 && devMouseTaken())))
        s_mUsed = 1;                /* (the race view runs: the mouse may be captured, mouseCamFrameEnd) */
    if (!padOn && !mouseOn)
        return 0;
    if (!s_testInit)
        testParse();
    s = &s_pc[player];
    test = s_testN > 0 && player == 0;
    if (modernPaused())
        dt = 0.0f;                  /* (PauseFreeze: the offset stands) */
    if (test) {
        int i;
        s_testTime += dt;
        i = (int)(s_testTime / PC_TEST_STEP);
        i = i >= s_testN ? s_testN - 1 : i;
        if (i != s_testIdx) {
            s_testIdx = i;
            logMsg("PADCAM: test target %i: yaw %g pitch %g (at %.2f s)", i, (double)s_testYaw[i],
                   (double)s_testPitch[i], (double)s_testTime);
        }
        yawT = s_testYaw[i];
        pitchT = s_testPitch[i];
        active = 1;
        s->lookBack = 0;
    } else {
        unsigned b;
        int stickOk = padOn && g_modern.gamepad && padConnected(modernPadSlot(player));
        if (!stickOk && !mouseOn) {
            s->yaw = s->pitch = 0.0f;
            s->lookBack = 0;
            return 0;
        }
        yawT = pitchT = 0.0f;
        s->lookBack = 0;
        if (stickOk) {
            free = inpPadCameraFree(player);
            if (!(free & 1) && !s->noted) {
                s->noted = 1;
                logMsg("PADCAM: player %i's bindings use the pad's right stick: no stick orbit", player + 1);
            }
            if (free & 1)
                padRightStick(modernPadSlot(player), &sx, &sy);
            b = padButtonsHeld(modernPadSlot(player));
            s->lookBack = (free & 2) && (b & PADB_RS) && !(b & PADB_LS);
            /* x: + right; the car's left is + yaw. y: + down (pulled back) */
            yawT = -sx * g_modern.padCameraYaw;
            sy = g_modern.padCameraInvertY ? -sy : sy;
            pitchT = sy * (sy > 0.0f ? PC_PITCH_UP : PC_PITCH_DOWN);
        }
        active = sx != 0.0f || sy != 0.0f;
        if (mouseOn) {              /* (modern MouseCamera: the latest of stick and mouse wins) */
            int dx, dy;
            float k = MC_DEG_PER_COUNT * g_modern.mouseCameraSens;
            if (s_mCaptured && mouseCamTake(&dx, &dy)) {
                s_mIdle = 0.0;
                s_mYaw -= (float)dx * k;                    /* mouse right: the camera to the car's right */
                s_mPitch += (float)(g_modern.mouseCameraInvertY ? -dy : dy) * k;    /* forward (dy < 0): lower */
                s_mYaw = s_mYaw < -180.0f ? -180.0f : s_mYaw > 180.0f ? 180.0f : s_mYaw;
                s_mPitch = s_mPitch < -PC_PITCH_DOWN ? -PC_PITCH_DOWN : s_mPitch > PC_PITCH_UP ? PC_PITCH_UP : s_mPitch;
            } else
                s_mIdle += dt;
            if (active) {
                s_mYaw = yawT, s_mPitch = pitchT;
                s_mIdle = 1e9;
            } else if (s_mIdle < g_modern.mouseCameraReturnDelay) {
                yawT = s_mYaw, pitchT = s_mPitch;
                active = 1;
            } else {
                s_mYaw = s->yaw, s_mPitch = s->pitch;   /* (the next motion continues from the returning camera) */
            }
        }
    }
    tau = active ? PC_FOLLOW_TAU / g_modern.padCameraSpeed : g_modern.padCameraReturn / 3.0f;
    s->yaw = approach(s->yaw, yawT, dt, tau);
    s->pitch = approach(s->pitch, pitchT, dt, tau);
    if (!active && fabsf(s->yaw) < 0.05f && fabsf(s->pitch) < 0.05f)
        s->yaw = s->pitch = 0.0f;   /* back: the original camera exactly */
    yaw = s->yaw;
    if (s->lookBack)
        yaw = yaw < 0.0f ? -180.0f : 180.0f;
    if (yaw == 0.0f && s->pitch == 0.0f)
        return 0;
    o->yaw = yaw;
    o->pitch = s->lookBack ? 0.0f : s->pitch;
    a = fabsf(o->yaw) > fabsf(o->pitch) ? fabsf(o->yaw) : fabsf(o->pitch);
    o->weight = a >= PC_FIX_FADE ? 1.0f : a / PC_FIX_FADE;
    return 1;
}

/* x turned about the unit axis a by the angle (cosine c, sine s): Rodrigues' formula */
static void rodrigues(float *x, const double *a, double c, double s)
{
    double v[3], ax[3], d;
    v[0] = x[0], v[1] = x[1], v[2] = x[2];
    ax[0] = a[1] * v[2] - a[2] * v[1];
    ax[1] = a[2] * v[0] - a[0] * v[2];
    ax[2] = a[0] * v[1] - a[1] * v[0];
    d = (a[0] * v[0] + a[1] * v[1] + a[2] * v[2]) * (1.0 - c);
    x[0] = (float)(v[0] * c + ax[0] * s + a[0] * d);
    x[1] = (float)(v[1] * c + ax[1] * s + a[1] * d);
    x[2] = (float)(v[2] * c + ax[2] * s + a[2] * d);
}

/* the rotation that takes the direction u onto w, on the three basis vectors (nothing when they are parallel) */
static void turnBasis(const double *u, const double *w, float *right, float *up, float *dir)
{
    double lu = sqrt(u[0] * u[0] + u[1] * u[1] + u[2] * u[2]), lw = sqrt(w[0] * w[0] + w[1] * w[1] + w[2] * w[2]);
    double a[3], la, c, s;
    if (lu < 1e-6 || lw < 1e-6)
        return;
    a[0] = u[1] * w[2] - u[2] * w[1];
    a[1] = u[2] * w[0] - u[0] * w[2];
    a[2] = u[0] * w[1] - u[1] * w[0];
    la = sqrt(a[0] * a[0] + a[1] * a[1] + a[2] * a[2]);
    if (la < 1e-9)
        return;
    s = la / (lu * lw);
    c = (u[0] * w[0] + u[1] * w[1] + u[2] * w[2]) / (lu * lw);
    a[0] /= la, a[1] /= la, a[2] /= la;
    rodrigues(right, a, c, s);
    rodrigues(up, a, c, s);
    rodrigues(dir, a, c, s);
}

void padCamRotate(const PADCAMVIEW *o, const float *C, float *pos, float *right, float *up, float *dir)
{
    static const double ay[3] = {0.0, 1.0, 0.0};
    double r = (double)o->yaw * 0.017453292519943295, c = cos(r), s = sin(r), v[3], w[3], hor, len, e, e2;
    float p[3];
    /* the yaw: about the world's vertical through C (+: from behind the car towards its left, the engine's left-
     * handed frame: right = up x forward) */
    p[0] = pos[0] - C[0], p[1] = pos[1] - C[1], p[2] = pos[2] - C[2];
    rodrigues(p, ay, c, s);
    rodrigues(right, ay, c, s);
    rodrigues(up, ay, c, s);
    rodrigues(dir, ay, c, s);
    /* the pitch: the elevation of C -> camera changed within the limits, the basis turned with it */
    v[0] = p[0], v[1] = p[1], v[2] = p[2];
    hor = sqrt(v[0] * v[0] + v[2] * v[2]);
    len = sqrt(hor * hor + v[1] * v[1]);
    if (o->pitch != 0.0f && hor > 1e-4) {
        e = atan2(v[1], hor) * 57.29577951308232;
        e2 = e + o->pitch;
        if (o->pitch < 0.0f && e2 < (e < PC_ELEV_MIN ? e : PC_ELEV_MIN))
            e2 = e < PC_ELEV_MIN ? e : PC_ELEV_MIN;
        if (o->pitch > 0.0f && e2 > (e > PC_ELEV_MAX ? e : PC_ELEV_MAX))
            e2 = e > PC_ELEV_MAX ? e : PC_ELEV_MAX;
        e2 *= 0.017453292519943295;
        w[0] = v[0] / hor * cos(e2) * len;
        w[1] = sin(e2) * len;
        w[2] = v[2] / hor * cos(e2) * len;
        turnBasis(v, w, right, up, dir);
        p[0] = (float)w[0], p[1] = (float)w[1], p[2] = (float)w[2];
    }
    pos[0] = C[0] + p[0], pos[1] = C[1] + p[1], pos[2] = C[2] + p[2];
}

void padCamCollide(const PADCAMVIEW *o, const float *C, float *pos, float *right, float *up, float *dir)
{
    static const float down[3] = {0.0f, -1.0f, 0.0f};
    float a[3], q[3], org[3];
    double d[3], total, u[3], w[3];
    COLLHIT hit;
    int i;
    if (o->weight <= 0.0f || !g_scene)
        return;
    a[0] = C[0], a[1] = C[1] + 0.15f, a[2] = C[2];
    q[0] = pos[0], q[1] = pos[1], q[2] = pos[2];
    for (i = 0; i < 3; i++)
        d[i] = (double)q[i] - a[i];
    total = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    memset(&hit, 0, sizeof(hit));
    if (total > 0.3 && !collSegmentClear(g_scene, a, q, COLLQ_NO_INST, &hit)) {
        double dh = hit.dist - 0.12, k;
        dh = dh < 0.25 ? 0.25 : dh;
        k = dh / total;
        if (k < 1.0)
            for (i = 0; i < 3; i++)
                q[i] = (float)(a[i] + d[i] * k);
    }
    org[0] = q[0], org[1] = q[1] > a[1] ? q[1] : a[1], org[2] = q[2];
    memset(&hit, 0, sizeof(hit));
    if (collRay(g_scene, org, down, org[1] - q[1] + 0.15f, COLLQ_NO_INST, &hit) && hit.point[1] + 0.12f > q[1])
        q[1] = hit.point[1] + 0.12f;
    for (i = 0; i < 3; i++)
        q[i] = pos[i] + (q[i] - pos[i]) * o->weight;
    if (q[0] == pos[0] && q[1] == pos[1] && q[2] == pos[2])
        return;
    for (i = 0; i < 3; i++) {
        u[i] = (double)C[i] - pos[i];
        w[i] = (double)C[i] - q[i];
        pos[i] = q[i];
    }
    turnBasis(u, w, right, up, dir);
}
