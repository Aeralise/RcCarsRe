/* The game modes of the mods' scripts (modern, not in the original game: the user's wish 2026-11-16; Lua API 1.4).
 * include\luamode.h has the overview. This file keeps the registry of the modes (rc.registerMode in a mod's onLoad),
 * the Quick race's choice and the one state of the race's mode: the clock, the timer, the countdown, the message,
 * the cars' teams, frozen flags, list texts and AI orders, the contacts of the frame and the results. Every change
 * goes through a setter here, so that in a network race (phase 2) the host's script alone decides and the clients
 * apply the host's messages through the same setters.
 *
 * What a mode with checkpoints = false changes in the race (the hooks, each marked in its file):
 *  - racelogic.c: no checkpoint passes (no laps, no finish line), the GPS arrow and the wrong-way sign off;
 *  - cockpit.c: no place picture and lap counter, the top timer shows the mode's remaining time (rc.mode.timer),
 *    the racer list shows the mode's texts (rc.mode.listText), the countdown and the message are drawn here;
 *  - raceresults.c: the mode's rows and title (rc.mode.finish), the profile's race record skipped;
 *  - racers.c: the AI cars by the script's orders (src\modern\modeai.c), frozen cars, another model
 *    (src\modern\modecar.c), at most maxCars cars;
 *  - carphys.c: a car put back goes to the nearest point of the AI paths (there are no checkpoints passed).
 * The race ends only by rc.mode.finish (every racer finishes at once, then the original's LevelFinish script and
 * its results page). */
#include <windows.h>
#include <math.h>
#include <string.h>
#include <stdlib.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "font.h"
#include "gamefont.h"
#include "modern.h"
#include "players.h"
#include "racers.h"
#include "racelogic.h"
#include "luafx.h"
#include "collreg.h"
#include "carphys.h"
#include "luamod.h"
#include "luamode.h"
#include "net.h"
#include "gmnet.h"
#include "devmode.h"

static MODEDEF s_def[MODE_MAX];
static int s_nDef;
static int s_sel = -1;              /* the Quick race's choice: -1 Race */

typedef struct MODECAR {
    int team;
    int frozen;
    int hasList;
    char list[48];                  /* the game's code page */
    unsigned listColor;
    int ai;                         /* MODEAI_* */
    int aiTarget;                   /* chase: racer index, -1: the nearest reachable of aiFrom */
    unsigned aiFrom;                /* flee: bit i = racer i is a threat (0: every other team); chase: the
                                     * targets to choose from (0: every other team) */
    float aiCaution;                /* flee: the clearance in metres the way away keeps from the threats */
    float aiSpeed;                  /* 0.1 .. 1 the throttle */
} MODECAR;

static struct {
    int active;                     /* the race runs this mode */
    MODEDEF d;                      /* a copy: the mode stays when its mod is reloaded during the race */
    int respawn;                    /* the game's resets allowed (registerMode's respawn, rc.mode.respawn) */
    int started;                    /* after GO */
    float clock;
    float timerEnd;                 /* clock at 0; < 0 no timer */
    int timerFired;
    int timerEdge;
    float cdEnd, cdLen;             /* the countdown: clock at 0 and its seconds; cdLen 0 none */
    char cdText[64];
    float msgEnd, msgLen;
    char msg[MODE_TEXT];
    unsigned msgColor;
    MODECAR car[MODE_CARS];
    int finished;
    MODERESULT res[MODE_CARS];
    int nRes;
    char title[64];
} s_st;

static unsigned s_contact[MODE_CARS];
static unsigned s_hudHide;          /* rc.hudParts: the parts the scripts hide */
static int s_loadDue;               /* onModeLoad is due: the race came up, or "Race again" */
static float s_holdUntil = -1.0f;   /* the results page held until this clock (-1 no hold) */
static int s_holdPending;           /* the finish script asked for it meanwhile */
static int s_holdCapture;           /* rc.mode.holdEnd{skippable = false}: the keys / buttons captured meanwhile */
static struct {                     /* the blocked resets for onRespawnBlocked */
    int car;
    char why[16];
} s_blocked[16];
static int s_nBlocked;
static float s_blockedAt[MODE_CARS];    /* (one event a car per second) */

/* ---- the registry ---- */

int modeRegister(const MODEDEF *d)
{
    int i;
    for (i = 0; i < s_nDef; i++)
        if (!_stricmp(s_def[i].id, d->id)) {
            s_def[i] = *d;
            return 1;
        }
    if (s_nDef >= MODE_MAX)
        return 0;
    s_def[s_nDef++] = *d;
    logMsg("Game modes: \"%s\" registered by the mod %s (%i mode(s))", d->id, d->owner, s_nDef);
    return 1;
}

void modeUnregisterOwner(const char *owner, int zip)
{
    char sel[32] = "";
    int i, k = 0;
    if (s_sel >= 0 && s_sel < s_nDef)
        lstrcpynA(sel, s_def[s_sel].id, sizeof(sel));
    for (i = 0; i < s_nDef; i++)
        if (s_def[i].ownerZip != zip || _stricmp(s_def[i].owner, owner))
            s_def[k++] = s_def[i];
    s_nDef = k;
    s_sel = sel[0] ? modeFindId(sel) : -1;  /* (back when the mod registers it again) */
    if (!sel[0])
        s_sel = -1;
}

int modeHidesInstance(const char *name)
{
    int i;
    size_t n;
    if (!name)
        return 0;
    for (i = 0; i < s_nDef; i++) {
        if (!(n = strlen(s_def[i].objPrefix)) || _strnicmp(name, s_def[i].objPrefix, n))
            continue;
        if (s_st.active && !_stricmp(s_st.d.id, s_def[i].id))
            return 0;               /* (this mode's own: loaded) */
        return 1;
    }
    return 0;
}

float modeAiPace(int *catchUp)
{
    *catchUp = !s_st.active || s_st.d.aiCatchUp;
    return s_st.active ? s_st.d.aiPace : 0.0f;
}

int modeCount(void)
{
    return s_nDef;
}

const MODEDEF *modeDef(int i)
{
    return i >= 0 && i < s_nDef ? &s_def[i] : NULL;
}

int modeFindId(const char *id)
{
    int i;
    for (i = 0; id && i < s_nDef; i++)
        if (!_stricmp(s_def[i].id, id))
            return i;
    return -1;
}

/* API 1.24 (registerMode's tracks; 2026-12-11, the user: Hot Pot only on Siberia and Jungle Beat, as on the PS2):
 * the names are resolved here (a mod may register its tracks after its modes) */
int modeOnTrack(const MODEDEF *d, int track)
{
    int i;
    if (!d || d->nTracks <= 0)
        return 1;
    for (i = 0; i < d->nTracks; i++)
        if (devTrackIndex(d->tracks[i]) == track)
            return 1;
    return 0;
}

int modeSelected(void)
{
    return s_sel >= 0 && s_sel < s_nDef ? s_sel : -1;
}

void modeSelect(int i)
{
    s_sel = i >= 0 && i < s_nDef ? i : -1;
}

/* the name in the current language (English as the fallback, then the first there is; the id without any) */
void modeNameForGame(const MODEDEF *d, char *out, int size)
{
    int l = luaLangIndex(), i;
    const char *s = d->name[l][0] ? d->name[l] : d->name[0];
    for (i = 0; !s[0] && i < 4; i++)
        s = d->name[i];
    luaTextToGame(s[0] ? s : d->id, out, size);
}

/* ---- the race ---- */

void modeRaceBegin(void)
{
    const char *force = getenv("RCCARSRE_MODE");
    memset(&s_st, 0, sizeof(s_st));
    if (force && *force) {          /* rebuild only, a test aid (default off): RCCARSRE_MODE=<id> races that mode
                                     * ("race": none) whatever the Mode chooser says */
        s_sel = modeFindId(force);
        logMsg("Game modes: RCCARSRE_MODE=%s: %s", force, s_sel >= 0 ? "chosen" : "no such mode, a race");
    }
    if (gsGetMode() == 7 || gsGetMode() == 8) {     /* the network (netmode.c): the session's mode, the host's choice */
        const char *id = force && *force ? force : gmRaceNetGetMode();
        int k = _stricmp(id, "race") ? modeFindId(id) : -1;
        if (k < 0) {
            if (id[0] && _stricmp(id, "race")) {
                logWarn("Game modes: the session's mode \"%s\" is not registered here (its mod is missing): a race", id);
                netModeReportMissing(id);
            }
            return;
        }
        if (!modeOnTrack(&s_def[k], gsGetTrack())) {     /* (1.24: every machine sees the same: a race) */
            logWarn("Game modes: the mode \"%s\" is not offered on this track: a race", s_def[k].id);
            return;
        }
        s_st.active = 1;
        s_st.d = s_def[k];
        s_st.respawn = s_st.d.respawn;
        s_loadDue = 1;
        s_st.timerEnd = -1.0f;
        logMsg("Game modes: the network race runs the mode \"%s\" (%s)", s_st.d.id,
               gsGetMode() == 7 ? "the host: this script decides" : "a client: the host's script decides");
        return;
    }
    if (gsGetMode() != 1 || modeSelected() < 0)
        return;
    if (!modeOnTrack(&s_def[s_sel], gsGetTrack())) {     /* (1.24: a mode not offered on this track: a race) */
        logWarn("Game modes: the mode \"%s\" is not offered on this track: a race", s_def[s_sel].id);
        return;
    }
    s_st.active = 1;
    s_st.d = s_def[s_sel];
    s_st.respawn = s_st.d.respawn;
    s_loadDue = 1;
    s_st.timerEnd = -1.0f;
    logMsg("Game modes: the race runs the mode \"%s\" (checkpoints %s, laps %s, AI %s, air tricks %s)", s_st.d.id,
           s_st.d.checkpoints ? "on" : "off", s_st.d.laps ? "on" : "off", s_st.d.aiScript ? "script" : "race",
           s_st.d.airTricks ? "on" : "off");
}

void modeRaceLeave(void)
{
    if (s_st.active)
        logMsg("Game modes: the race of \"%s\" left", s_st.d.id);
    modeAiEnd();
    modeCarResetAll();
    s_holdCapture = 0;                  /* (luamod.c releases the capture itself when the race is left) */
    s_holdUntil = -1.0f;
    s_holdPending = 0;
    memset(&s_st, 0, sizeof(s_st));
    s_loadDue = 0;
}

/* the state of a new round (GO and "Race again"); the mode stays */
static void stateClear(void)
{
    int i;
    s_st.started = 0;
    s_st.clock = 0.0f;
    s_st.timerEnd = -1.0f;
    s_st.timerFired = s_st.timerEdge = 0;
    s_st.cdLen = s_st.msgLen = 0.0f;
    s_st.finished = 0;
    s_st.nRes = 0;
    s_st.title[0] = 0;
    for (i = 0; i < MODE_CARS; i++) {
        memset(&s_st.car[i], 0, sizeof(MODECAR));
        s_st.car[i].aiSpeed = 1.0f;
        s_st.car[i].aiTarget = -1;
        s_st.car[i].aiCaution = 6.0f;
    }
    memset(s_contact, 0, sizeof(s_contact));
    s_nBlocked = 0;
    memset(s_blockedAt, 0, sizeof(s_blockedAt));
    s_holdUntil = -1.0f;
    s_holdPending = 0;
}

void modeRaceAgain(void)
{
    if (!s_st.active)
        return;
    stateClear();
    modeAiEnd();
    modeCarResetAll();
    s_loadDue = 1;
    if (s_holdCapture) {                /* (the end's hold: luamod.c releases the capture too) */
        s_holdCapture = 0;
        luaFxCapture(0);
    }
    logMsg("Game modes: race again: the state of \"%s\" reset", s_st.d.id);
}

int modeTakeLoad(void)
{
    int d = s_loadDue && s_st.active;
    s_loadDue = 0;
    return d;
}

int modeActive(void)
{
    return s_st.active;
}

const MODEDEF *modeActiveDef(void)
{
    return s_st.active ? &s_st.d : NULL;
}

int modeNoCheckpoints(void)
{
    return s_st.active && !s_st.d.checkpoints;
}

int modeNoLaps(void)
{
    return s_st.active && !s_st.d.laps;
}

/* API 1.32: a mode may traverse the physical checkpoint list in reverse without modifying the track. */
int modeReverseCheckpoints(void)
{
    return s_st.active && s_st.d.checkpoints && s_st.d.reverseCheckpoints;
}

/* API 1.25 (registerMode's airTricks; 2026-12-11, the user's PS2-style Stunt Race): the air tricks' input is on */
int modeAirTricks(void)
{
    return s_st.active && s_st.d.airTricks;
}

int modeMaxCars(void)
{
    if (!s_st.active)
        return MODE_CARS;
    return s_st.d.maxCars < 1 ? MODE_CARS : s_st.d.maxCars;
}

int modeStarted(void)
{
    return s_st.active && s_st.started;
}

void modeStart(void)
{
    if (!s_st.active)
        return;
    stateClear();
    s_st.started = 1;
    modeAiBegin();
}

void modeFrame(float dt)
{
    if (!s_st.active || !s_st.started)
        return;
    s_st.clock += dt;
    if (s_holdUntil >= 0.0f && s_st.clock >= s_holdUntil)
        modeReleaseResults();
    if (s_st.timerEnd >= 0.0f && !s_st.timerFired && s_st.clock >= s_st.timerEnd) {
        s_st.timerFired = 1;
        s_st.timerEdge = 1;
    }
}

int modeTimerFired(void)
{
    int e = s_st.timerEdge;
    s_st.timerEdge = 0;
    return e;
}

float modeClock(void)
{
    return s_st.clock;
}

/* ---- the setters ---- */

void modeSetCountdown(float seconds, const char *text)
{
    if (seconds > 99.0f)
        seconds = 99.0f;
    s_st.cdLen = seconds > 0.0f ? seconds : 0.0f;
    s_st.cdEnd = s_st.clock + s_st.cdLen;
    lstrcpynA(s_st.cdText, text ? text : "", sizeof(s_st.cdText));
    if (s_st.cdLen <= 0.0f && s_st.cdText[0]) {      /* (no seconds: only the text, as at 0) */
        s_st.cdLen = 0.001f;
        s_st.cdEnd = s_st.clock;
    }
}

void modeSetMessage(const char *text, float seconds, unsigned color)
{
    lstrcpynA(s_st.msg, text ? text : "", sizeof(s_st.msg));
    s_st.msgLen = seconds > 0.0f ? (seconds < 60.0f ? seconds : 60.0f) : 0.0f;
    s_st.msgEnd = s_st.clock + s_st.msgLen;
    s_st.msgColor = (color >> 24) ? color : 0xff000000u | color;
}

void modeSetTimer(float seconds)
{
    s_st.timerFired = s_st.timerEdge = 0;
    s_st.timerEnd = seconds > 0.0f ? s_st.clock + seconds : -1.0f;
}

float modeTimeLeft(void)
{
    float t;
    if (!s_st.active || s_st.timerEnd < 0.0f)
        return -1.0f;
    t = s_st.timerEnd - s_st.clock;
    return t > 0.0f ? t : 0.0f;
}

void modeSetFreeze(int car, int on)
{
    if (car >= 0 && car < MODE_CARS)
        s_st.car[car].frozen = on != 0;
}

int modeFrozen(int car)
{
    return s_st.active && car >= 0 && car < MODE_CARS && s_st.car[car].frozen;
}

void modeSetTeam(int car, int team)
{
    if (car >= 0 && car < MODE_CARS)
        s_st.car[car].team = team;
}

int modeTeam(int car)
{
    return car >= 0 && car < MODE_CARS ? s_st.car[car].team : 0;
}

void modeSetListText(int car, const char *text, unsigned color, int on)
{
    MODECAR *c;
    if (car < 0 || car >= MODE_CARS)
        return;
    c = &s_st.car[car];
    c->hasList = on;
    lstrcpynA(c->list, text ? text : "", sizeof(c->list));
    c->listColor = (color >> 24) ? color : 0xff000000u | color;
}

void modeSetAi(int car, int mode, int target, unsigned from, float speed, float caution)
{
    MODECAR *c;
    if (car < 0 || car >= MODE_CARS)
        return;
    c = &s_st.car[car];
    c->ai = mode;
    c->aiTarget = target;
    c->aiFrom = from;
    c->aiSpeed = speed < 0.1f ? 0.1f : speed > 1.0f ? 1.0f : speed;
    c->aiCaution = caution < 1.0f ? 1.0f : caution > 30.0f ? 30.0f : caution;
}

int modeAiMode(int car)
{
    if (!s_st.active || !s_st.started || car < 0 || car >= MODE_CARS)
        return MODEAI_PATH;
    return s_st.car[car].ai;
}

/* (modeai.c reads the order) */
int modeAiOrder(int car, int *target, unsigned *from, float *speed, float *caution)
{
    const MODECAR *c;
    *target = -1, *from = 0, *speed = 1.0f, *caution = 6.0f;
    if (!s_st.active || !s_st.started || car < 0 || car >= MODE_CARS)
        return MODEAI_PATH;
    c = &s_st.car[car];
    *target = c->aiTarget;
    *from = c->aiFrom;
    *speed = c->aiSpeed;
    *caution = c->aiCaution;
    return c->ai;
}

void modeSetResults(const MODERESULT *r, int n, const char *title)
{
    int i, j;
    if (n > MODE_CARS)
        n = MODE_CARS;
    memcpy(s_st.res, r, sizeof(MODERESULT) * (size_t)n);
    for (i = 1; i < n; i++)         /* by place */
        for (j = i; j > 0 && s_st.res[j].place < s_st.res[j - 1].place; j--) {
            MODERESULT t = s_st.res[j];
            s_st.res[j] = s_st.res[j - 1];
            s_st.res[j - 1] = t;
        }
    s_st.nRes = n;
    lstrcpynA(s_st.title, title ? title : "", sizeof(s_st.title));
    s_st.finished = 1;
    s_st.timerEnd = -1.0f;
    for (i = 0; i < n; i++)
        logLevel(5, "Game modes: result %i: racer %i \"%s\"\n", s_st.res[i].place, s_st.res[i].car, s_st.res[i].text);
}

/* the results page held: the race's finish script (LevelFinish: "3 ShowTable") asks for it as usual, it comes
 * when the hold ends or the script lets it */
void modeHoldResults(float seconds)
{
    s_holdUntil = seconds > 0.0f ? s_st.clock + seconds : -1.0f;
}

/* the end held and, unless skippable, nothing the player presses reaches the race or the pause menu meanwhile
 * (luafx.c's input capture: Esc / Start, the car's controls); closing the window still quits */
void modeHoldEnd(float seconds, int skippable)
{
    modeHoldResults(seconds);
    if (!skippable && seconds > 0.0f) {
        s_holdCapture = 1;
        luaFxCapture(1);
    }
    logLevel(5, "Game modes: the end held for %.1f s (%s)\n", seconds, skippable ? "skippable" : "not skippable");
}

void modeReleaseResults(void)
{
    int pending = s_holdPending;
    if (s_holdCapture) {
        s_holdCapture = 0;
        luaFxCapture(0);
    }
    s_holdUntil = -1.0f;
    s_holdPending = 0;
    if (pending) {
        logLevel(5, "Game modes: the held results page now\n");
        resultsShow();
    }
}

int modeResultsHeld(void)
{
    if (!s_st.active || s_holdUntil < 0.0f)
        return 0;
    s_holdPending = 1;
    logLevel(5, "Game modes: the results page held for %.1f s\n", s_holdUntil - s_st.clock);
    return 1;
}

int modeFinished(void)
{
    return s_st.active && s_st.finished;
}

int modeResults(const MODERESULT **r, const char **title)
{
    if (!s_st.active || !s_st.finished)
        return 0;
    *r = s_st.res;
    *title = s_st.title;
    return s_st.nRes;
}

/* ---- the contacts of the frame ---- */

void modeContact(int a, int b)
{
    if (a < 0 || b < 0 || a >= MODE_CARS || b >= MODE_CARS)
        return;
    s_contact[a] |= 1u << b;
    s_contact[b] |= 1u << a;
}

unsigned modeContacts(int car)
{
    return car >= 0 && car < MODE_CARS ? s_contact[car] : 0;
}

void modeContactsClear(void)
{
    memset(s_contact, 0, sizeof(s_contact));
}

/* ---- the HUD ---- */

int modeHudTime(float *t)
{
    float l = modeTimeLeft();
    if (l < 0.0f)
        return 0;
    *t = l;
    return 1;
}

const char *modeListText(int car, unsigned *color)
{
    if (!s_st.active || car < 0 || car >= MODE_CARS || !s_st.car[car].hasList)
        return NULL;
    *color = s_st.car[car].listColor;
    return s_st.car[car].list;
}

/* a text centred at (0.5, y) of the screen, the font at its scale x k (the UI scale and HudScale included), with
 * a dark shadow */
static void centredText(FONT *f, const char *text, float y, float k, unsigned color)
{
    float keep, base, r[4], h;
    unsigned shadow = (color & 0xff000000u) >> 1 & 0xff000000u;
    if (!f || !fontReady(f) || !text[0])
        return;
    keep = f->scale;
    base = keep > 0.0f ? keep : g_modern.uiScale;
    f->scale = base * k * (g_modern.hudScale > 0.0f ? g_modern.hudScale : 1.0f);
    h = (float)fontLineHeight(f);
    r[0] = 0.0f;
    r[2] = (float)g_screenW;
    r[1] = y * (float)g_screenH - h;
    r[3] = y * (float)g_screenH + h;
    {
        float s[4] = {r[0] + 2.0f, r[1] + 2.0f, r[2] + 2.0f, r[3] + 2.0f};
        fontDrawTextF(f, text, s, FONT_PROP | FONT_HCENTER | FONT_VCENTER, shadow);
    }
    fontDrawTextF(f, text, r, FONT_PROP | FONT_HCENTER | FONT_VCENTER, color);
    f->scale = keep;
}

/* the countdown (the cockpit's number font, each second popping from 1.8 to 1 times 5 in its first quarter, then
 * the text, Smash26 x 3, for 1.5 s) and the message (Smash26 x 2 at 0.64 of the height, under the start pictures, fading out in its last 0.4 s);
 * called by the cockpit's draw (single view) */
void modeHudDraw(void)
{
    char t[16];
    if (!s_st.active || !s_st.started)
        return;
    if (s_st.cdLen > 0.0f) {
        float left = s_st.cdEnd - s_st.clock;
        if (left > 0.0f) {
            int n = (int)ceilf(left);
            float in = (float)n - left, k = in < 0.25f ? 1.8f - in * 3.2f : 1.0f;
            wsprintfA(t, "%d", n);
            centredText(g_fontCockpit, t, 0.42f, 5.0f * k, 0xffffffffu);
        } else if (left > -1.5f) {
            float a = left > -1.2f ? 1.0f : (1.5f + left) / 0.3f;
            centredText(g_fontSmash26, s_st.cdText, 0.42f, 3.0f, (unsigned)(a * 255.0f) << 24 | 0xffd040u);
        }
    }
    if (s_st.msgLen > 0.0f && s_st.msg[0]) {
        float left = s_st.msgEnd - s_st.clock;
        if (left > 0.0f) {
            float a = left > 0.4f ? 1.0f : left / 0.4f;
            unsigned al = (unsigned)((float)(s_st.msgColor >> 24) * a) << 24;
            centredText(g_fontSmash26, s_st.msg, 0.64f, 2.0f, al | (s_st.msgColor & 0xffffffu));
        }
    }
}

/* ---- the respawn (carphys.c 0x508d50's hook) ---- */

int modeRespawnPoint(const float *from, float *pos, float *dir)
{
    if (!modeNoCheckpoints() || !s_st.started)
        return 0;
    return modeRoadNearest(from, pos, dir);
}

/* ---- the respawn rule ---- */

int modeNoRespawn(void)
{
    return s_st.active && !s_st.respawn;
}

void modeSetRespawn(int on)
{
    s_st.respawn = on != 0;
}

int modeRespawnBlocked(int car, const char *why)
{
    if (!modeNoRespawn() || !why || !strcmp(why, "race") || !strcmp(why, "mode") || car < 0 || car >= MODE_CARS)
        return 0;
    if (netModeRole() == 2) {           /* a client: the host's script decides; it is told about the own car */
        if (s_st.clock - s_blockedAt[car] >= 1.0f || s_st.clock < s_blockedAt[car]) {
            s_blockedAt[car] = s_st.clock;
            netModeReportBlocked(car, why);
        }
        return 1;
    }
    if (s_st.clock - s_blockedAt[car] >= 1.0f || s_st.clock < s_blockedAt[car]) {
        s_blockedAt[car] = s_st.clock;
        logLevel(5, "Game modes: the reset of racer %i (%s) blocked: the mode decides\n", car, why);
        if (s_nBlocked < 16) {
            s_blocked[s_nBlocked].car = car;
            lstrcpynA(s_blocked[s_nBlocked].why, why, sizeof(s_blocked[0].why));
            s_nBlocked++;
        }
    }
    return 1;
}

/* the host: a client's blocked reset of its own car (netmode.c), for onRespawnBlocked like the host's own */
void modeNetBlocked(int car, const char *why)
{
    if (!s_st.active || car < 0 || car >= MODE_CARS || s_nBlocked >= 16)
        return;
    if (s_st.clock - s_blockedAt[car] < 1.0f && s_st.clock >= s_blockedAt[car])
        return;                         /* (one a car per second, the host's own test of that car included) */
    s_blockedAt[car] = s_st.clock;
    s_blocked[s_nBlocked].car = car;
    lstrcpynA(s_blocked[s_nBlocked].why, why, sizeof(s_blocked[0].why));
    s_nBlocked++;
}

int modeHost(void)
{
    return netModeRole() != 2;
}

int modeTakeBlocked(int *car, char *why, int size)
{
    if (s_nBlocked < 1)
        return 0;
    *car = s_blocked[0].car;
    lstrcpynA(why, s_blocked[0].why, size);
    memmove(&s_blocked[0], &s_blocked[1], sizeof(s_blocked[0]) * (size_t)(--s_nBlocked));
    return 1;
}

int modeRespawnCar(int car)
{
    COLLOBJ *obj = NULL;
    CARPHYS *c;
    if (!s_st.active)
        return 0;
    if (netModeRole()) {                /* the network: a car is put back by its own machine */
        RACECAR *own = racersPlayerCar(0);
        if (!own || own->index != car) {
            if (netModeRole() != 1)
                return 0;
            netModeSendRespawn(car);
            logLevel(5, "Game modes: racer %i's machine is told to put it back on the road\n", car);
            return 1;
        }
    }
    if (!racerCar(car, NULL, NULL, NULL, &obj) || !obj || !(c = racerPhys(obj)))
        return 0;
    carPhysResetReason("mode");
    carPhysResetToCheckpoint(c);
    logLevel(5, "Game modes: racer %i put back on the road by the mode\n", car);
    return 1;
}

/* ---- the HUD's parts (rc.hudParts, registerMode's hud) ---- */

int hudPartHidden(unsigned part)
{
    return ((s_hudHide | (s_st.active ? s_st.d.hudHide : 0u)) & part) != 0;
}

void hudPartsSet(unsigned hide, unsigned mask)
{
    s_hudHide = (s_hudHide & ~mask) | (hide & mask);
}

unsigned hudPartsScript(void)
{
    return s_hudHide | (s_st.active ? s_st.d.hudHide : 0u);
}

void hudPartsRelease(void)
{
    if (s_hudHide)
        logLevel(5, "Game modes: the scripts' hidden HUD parts (0x%x) shown again\n", s_hudHide);
    s_hudHide = 0;
}
