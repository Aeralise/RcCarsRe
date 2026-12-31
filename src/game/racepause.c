/* The race's pause: the pause menu (Esc on the race screen, 0x4c8aa0: the broadcast 0x83 {1, 2} and the screen
 * 0x43fa50(0x4de690, 0x4c73d0, 4, -1) - flags 4: gmp is idle while it is on the stack, so the race clock, the cars,
 * the AI, the level objects and the particles stand; GSND pauses the effects and the music its map track at 0x83)
 * and the quick pause 0x4caa60 (the "pause" sign of the cockpit, message 1). Read from the disassembly of 0x4c73d0
 * (and its jump tables 0x4c7704 / 0x4c7718), 0x4c7950, 0x4c88e0, 0x4c81a0, 0x4c85b0, 0x4c87b0, 0x4c77f0,
 * 0x4c7840, 0x4c7790, 0x4c78d0, 0x4caa60 and 0x4de690.
 *
 * The menu (over the dimmed race; Settings\dlgINRACE places the four buttons):
 *  - "Graphics options" (0x272e): Gamma (0x2a45, slider 1 .. 200 step 20; only with Gamma_Changes, live through
 *    0x4ace80), Texture quality (0x27aa: Low / Medium / High = VIDEO_TexQual 2 / 1 / 0);
 *  - "Cockpit options" (0x272f): Opponent list (0x2a40), Map (0x2a58), Direct arrows (0x2a41) - Off / On =
 *    Cockpit/ShowList, ShowMap, DirectArrow;
 *  - "Sound options" (0x2739): Sound volume (0x2ac6, 0 .. 100 step 10, live 0x495a60: (v - 100) * 0.2 dB),
 *    Background volume (0x2ac7, live 0x4863c0: v - 100);
 *  - "Controls" (0x2a4d): Joystick sensitivity (0x284e), Joystick deadzone (0x284f), 0 .. 100 step 10, only with a
 *    joystick (Input/KbdJoy1 and Input/Joy1Name);
 *  - the buttons (`&MBB`): Abort (0x274e) - the level is unloaded, the menus come back (0x48c5e0(3)); Reset to
 *    track (42000; "Reset to start" 0xa411 in the modes 2 / 3; none in 9 / 10) - the player's car goes back to the
 *    track (0x4f6c60); Apply (0x2756) - back to the race, also Esc; Race again (0x2753; none in the modes 5 and
 *    8) - the race reset 0x27e (the results table's "Race again").
 *  Every button and Esc fade the menu out in 0.5 s (0x268), then 0x26b with the button: the menu goes (its
 *  GMP_TERM_DIALOG: 0x83 {0, 2} - the effects and the map track go on - and the settings into the configuration,
 *  0x4c85b0), then the button's action. A changed texture quality reloads the textures (0x48f130(1)) and pauses
 *  the race quickly (0x27d to the race screen -> 0x4caa60(1)).
 * The menu's own dialog procedure 0x4de690 (gmrdlg.c gmrRaceDialogProc) plays the menus' music while it is on.
 *
 * Nothing is saved: the settings go into the configuration store in memory only (the rebuild writes no
 * configuration file); the original's GSYS 0x27a save is not part of this menu either. No player data is touched.
 * Interim / not rebuilt:
 *  - the network modes 7 / 8 (the menu closes when the race screen is not on top; 0x3ff / 0x403 / 0x26e, the
 *    "Synchronization with server" box 0xa47e, chat 0x4ee9, the timed send 0x4a8330 of gmnet.c) are not rebuilt
 *    here (0x4f6b50 of the modes 2 / 3 is: Reset to track);
 *  - a configuration variable that is missing reads as the default the original registers (Sound: 0x4835a0 -
 *    Use_Sound 1, SoundVolume 70, SoundBkVolume 100; Video: 0x490210 - VIDEO_Gamma 100, VIDEO_TexQual 1; Cockpit
 *    switches 1 (0x4e27d0); Input/KbdJoy1 0); the rebuild's configuration store has no registered defaults. */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "gamefont.h"
#include "gminput.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "players.h"
#include "music.h"
#include "snd.h"
#include "race.h"
#include "racers.h"
#include "racelogic.h"
#include "luamod.h"

enum {
    ID_GFX = 0xc80, ID_GAMMA, ID_TEXQUAL, ID_COCKPIT, ID_LIST, ID_MAP, ID_ARROWS, ID_SOUND, ID_VOLUME, ID_BKVOLUME,
    ID_CONTROLS, ID_JOYSENS, ID_JOYDZONE, ID_APPLY, ID_ABORT, ID_RESET, ID_RACEAGAIN
};

static int s_quick;                 /* 0x14a4b44 the quick pause */
static int s_quickShown;            /* 0x14a4b48 its sign is on */
static int s_texChoice;             /* 0x14a48f0 the texture quality's choice when the menu came; at the end: 1 when
                                     * it changed */

static const float s_full[4] = {0.0f, 0.0f, 1.0f, 1.0f};      /* 0x564830 */

/* a configuration value, or the default the original registers for it (see the file's comment) */
static int cfgInt(const char *section, const char *name, int def)
{
    int v;
    return cfgGetInt(section, name, &v) ? v : def;
}

/* @ 0x4caa60  the quick pause: 1 on (not in a demo: 0x83 {1, 1}, gmp idle), 0 off (gmp's idle cleared completely,
 * 0x83 {0, 1}), 2 the other way */
int racePauseQuick(int how)
{
    int p[2];
    switch (how) {
    case 0:
        s_quick = 0;
        while (gmpIsGMPIdle())
            gmpClearGMPIdle();
        p[0] = 0, p[1] = 1;
        gmpBroadcastMsg(0x83, p, 0);
        logLevel(5, "RACE: quick pause off\n");
        luaEvPause(0, 1);               /* (modern Lua: onResume) */
        return 1;
    case 1:
        if (g_gameFlags & 0x200)
            return 0;
        p[0] = 1, p[1] = 1;
        gmpBroadcastMsg(0x83, p, 0);
        gmpSetGMPIdle();
        s_quick = 1;
        logLevel(5, "RACE: quick pause on\n");
        luaEvPause(1, 1);               /* (modern Lua: onPause("quick")) */
        return 1;
    case 2:
        return racePauseQuick(s_quick == 0);
    }
    return 0;
}

int racePauseIsQuick(void)
{
    return s_quick;
}

/* the race screen's GMP_TIMER part (0x4c90f9): the cockpits' pause sign (message 1, 60 s) while the quick pause is
 * on, taken away once when it ends */
void racePauseSign(void)
{
    int i;
    if (s_quick) {
        for (i = 0; i < 2; i++)
            cockpitMessage(i, 1, 60.0f, 0.0f, 0);
        s_quickShown = s_quick;
        return;
    }
    if (s_quickShown)
        for (i = 0; i < 2; i++)
            cockpitMessage(i, -1, 0.0f, 0.0f, 0);
    s_quickShown = s_quick;
}

/* a header text (`&STT`, Smash26 left aligned, white, a rule under it) */
static int header(GMPGROUP *g, int nmb, UINT_PTR text, const float *r)
{
    GMPADDR *a = gmpGroupCreateMember(g, GMR_STT, nmb, 6);
    if (!a)
        return 1;                       /* (the original goes on with a NULL address: the setters refuse it) */
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffffffu, 0);
    gmrStaticSetText(a, text);
    gmrStaticSetLine(a, 0x400000, -1);
    return 1;
}

static GMPADDR *slider(GMPGROUP *g, int nmb, UINT_PTR title, const float *r, int min, int max, int step)
{
    GMPADDR *a = gmpGroupCreateMember(g, GMR_SLD, nmb, 0x2006);
    if (!a)
        return NULL;
    gmpSetRect(a, r);
    gmrSliderSetup(a, title, NULL, 0.5f);
    gmrSliderSetup(a, 0, NULL, 0.5f);
    gmrSliderSetRange(a, min, max, step);
    return a;
}

static GMPADDR *choice(GMPGROUP *g, int nmb, UINT_PTR title, const float *r)
{
    GMPADDR *a = gmpGroupCreateMember(g, GMR_ENM, nmb, 0x2006);
    if (!a)
        return NULL;
    gmpSetRect(a, r);
    gmrEnumSetup(a, title, NULL, 0.5f, 1);
    gmrEnumSetup(a, 0, NULL, 0.5f, 1);
    gmrEnumSetValueWidth(a, 0.9f);
    return a;
}

static void button(GMPGROUP *g, int nmb, UINT_PTR text, int look, const float *r)
{
    GMPADDR *a = gmpGroupCreateMember(g, GMR_MBB, nmb, 0x2006);
    if (!a)
        return;
    gmpSetRect(a, r);
    gmrMsgButtonSet(a, text, look);
}

/* the next row: 1/60 below the last one, 1/24 high */
static void nextRow(float *r)
{
    r[1] = r[3] + 0.016666668f;
    r[3] = r[1] + 0.041666668f;
}

/* the rows of a section: 0.1 in, 0.3 wider */
static void indent(float *r, int in)
{
    if (in) {
        r[0] += 0.1f;
        r[2] += 0.3f;
    } else {
        r[0] -= 0.1f;
        r[2] -= 0.3f;
    }
}

/* @ 0x4c88e0  the buttons' rectangles from Settings\dlgINRACE (table 0x56ef10) */
static int pauseLayout(GMPGROUP *g)
{
    static const struct {
        int nmb;
        const char *key;
    } t[4] = {{ID_APPLY, "buttonBack"}, {ID_ABORT, "buttonAbort"}, {ID_RESET, "buttonReset"},
              {ID_RACEAGAIN, "buttonRaceAgain"}};
    int i;
    for (i = 0; i < 4; i++) {
        GMPADDR *a = gmpGroupFind(g, GMR_MBB, t[i].nmb);
        if (!a || !gmrDialogLayout(a, "dlgINRACE", t[i].key))
            return 0;
    }
    return 1;
}

/* @ 0x4c81a0  the widgets from the configuration */
static int pauseLoad(GMPGROUP *g)
{
    GMPADDR *a;
    int q, joy = 0, mode = gsGetMode();
    char name[0x100];
    a = gmpGroupFind(g, 0, ID_GAMMA);
    if (cfgInt(NULL, "Gamma_Changes", 0))
        gmrSliderSet(a, cfgInt("Video", "VIDEO_Gamma", 100));
    else
        gmpGroupSetSelectable(g, a, 0);
    a = gmpGroupFind(g, 0, ID_TEXQUAL);
    q = cfgInt("Video", "VIDEO_TexQual", 1);
    s_texChoice = q == 0 ? 2 : q == 1 ? 1 : 0;
    gmrEnumSelect(a, s_texChoice, 0);
    logLevel(5, "RACE: pause: VIDEO_TexQual %i -> choice %i (shown %i)\n", q, s_texChoice, gmrEnumGetIndex(a));   /* (rebuild only) */
    gmrEnumSelect(gmpGroupFind(g, 0, ID_ARROWS), cfgInt("Cockpit", "DirectArrow", 1), 0);
    gmrEnumSelect(gmpGroupFind(g, 0, ID_MAP), cfgInt("Cockpit", "ShowMap", 1), 0);
    gmrEnumSelect(gmpGroupFind(g, 0, ID_LIST), cfgInt("Cockpit", "ShowList", 1), 0);
    gmrSliderSet(gmpGroupFind(g, 0, ID_VOLUME), cfgInt("Sound", "SoundVolume", 70));
    gmrSliderSet(gmpGroupFind(g, 0, ID_BKVOLUME), cfgInt("Sound", "SoundBkVolume", 100));
    if (!cfgInt(NULL, "SND_Init", 0) || !cfgInt("Sound", "Use_Sound", 1))
        gmpGroupSetSelectable(g, gmpGroupFind(g, 0, ID_VOLUME), 0);
    /* (the original reads Sound/SoundBkVolume here, not Use_BkSound: a background volume of 0 locks its slider) */
    if (!cfgInt(NULL, "SNDMP_Init", 0) || !cfgInt("Sound", "SoundBkVolume", 100))
        gmpGroupSetSelectable(g, gmpGroupFind(g, 0, ID_BKVOLUME), 0);
    if (mode != 9 && mode != 10) {
        name[0] = 0;
        cfgGetStr("Input", "Joy1Name", name, sizeof(name));
        joy = cfgInt("Input", "KbdJoy1", 0) && name[0];
        if (!joy && inpJoystickReady(0))
            joy = 1;                        /* (modern, [Controls] Gamepad) player 1's gamepad is connected */
    }
    a = gmpGroupFind(g, 0, ID_JOYSENS);
    if (joy)
        gmrSliderSet(a, cfgInt("Input", "Joy1Sens", 0));
    else
        gmpGroupSetSelectable(g, a, 0);
    a = gmpGroupFind(g, 0, ID_JOYDZONE);
    if (joy)
        gmrSliderSet(a, cfgInt("Input", "Joy1DZone", 0));
    else
        gmpGroupSetSelectable(g, a, 0);
    if (mode == 9 || mode == 10)
        gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_MBB, ID_RESET), 0);
    if (mode == 8 || mode == 5)
        gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_MBB, ID_RACEAGAIN), 0);
    return 1;
}

/* @ 0x4c7950  the widgets: four sections of a header and its rows, then the four buttons, the layout and the
 * values */
static int pauseBuild(GMPGROUP *g)
{
    float r[4] = {0.13f, 0.05f, 0.45f, 0.09166667f};
    GMPADDR *a;
    int mode;
    header(g, ID_GFX, 0x272e, r);                           /* "Graphics options" */
    nextRow(r);
    indent(r, 1);
    if (!slider(g, ID_GAMMA, 0x2a45, r, 1, 200, 20))        /* "Gamma" */
        return 0;
    nextRow(r);
    if (!(a = choice(g, ID_TEXQUAL, 0x27aa, r)))            /* "Texture quality" */
        return 0;
    gmrEnumAdd(a, 0x19, 2);                                 /* Low */
    gmrEnumAdd(a, 0x1a, 1);                                 /* Medium */
    gmrEnumAdd(a, 0x1b, 0);                                 /* High */
    nextRow(r);
    indent(r, 0);
    header(g, ID_COCKPIT, 0x272f, r);                       /* "Cockpit options" */
    nextRow(r);
    indent(r, 1);
    if (!(a = choice(g, ID_LIST, 0x2a40, r)))               /* "Opponent list" */
        return 0;
    gmrEnumNoYes(a);
    nextRow(r);
    if (!(a = choice(g, ID_MAP, 0x2a58, r)))                /* "Map" */
        return 0;
    gmrEnumNoYes(a);
    nextRow(r);
    if (!(a = choice(g, ID_ARROWS, 0x2a41, r)))             /* "Direct arrows" */
        return 0;
    gmrEnumNoYes(a);
    nextRow(r);
    indent(r, 0);
    header(g, ID_SOUND, 0x2739, r);                         /* "Sound options" */
    nextRow(r);
    indent(r, 1);
    if (!slider(g, ID_VOLUME, 0x2ac6, r, 0, 100, 10))       /* "Sound volume" */
        return 0;
    nextRow(r);
    if (!slider(g, ID_BKVOLUME, 0x2ac7, r, 0, 100, 10))     /* "Background volume" */
        return 0;
    nextRow(r);
    indent(r, 0);
    header(g, ID_CONTROLS, 0x2a4d, r);                      /* "Controls" */
    nextRow(r);
    indent(r, 1);
    if (!slider(g, ID_JOYSENS, 0x284e, r, 0, 100, 10))      /* "Joystick sensitivity" */
        return 0;
    nextRow(r);
    if (!slider(g, ID_JOYDZONE, 0x284f, r, 0, 100, 10))     /* "Joystick deadzone" */
        return 0;
    /* the buttons; their places come from dlgINRACE (0x4c88e0) */
    r[0] = 0.51125f, r[1] = 0.9f, r[2] = 0.68f, r[3] = 0.96f;
    button(g, ID_ABORT, 0x274e, 1, r);                      /* "Abort" */
    r[0] = 1.0f - r[2];
    r[2] = r[0] + 0.16875f;
    mode = gsGetMode();
    button(g, ID_RESET, mode == 2 || mode == 3 ? 0xa411 : 42000, 0, r);    /* "Reset to start" / "Reset to track" */
    r[0] = 0.32f;
    r[2] = 0.48874998f;
    button(g, ID_APPLY, 0x2756, 0, r);                      /* "Apply" */
    r[0] = 1.0f - r[2];
    r[2] = r[0] + 0.16875f;
    button(g, ID_RACEAGAIN, 0x2753, 1, r);                  /* "Race again" */
    if (!pauseLayout(g))
        logLevel(2, "RACE: pause: Settings dlgINRACE incomplete, the buttons keep their places\n");   /* (rebuild only) */
    return pauseLoad(g);
}

/* @ 0x4c85b0  the widgets into the configuration (the menu's GMP_TERM_DIALOG) */
static void pauseSave(GMPGROUP *g)
{
    GMPADDR *a;
    int i;
    if (cfgInt(NULL, "Gamma_Changes", 0))
        cfgSetInt("Video", "VIDEO_Gamma", gmrSliderGet(gmpGroupFind(g, 0, ID_GAMMA)));
    a = gmpGroupFind(g, 0, ID_TEXQUAL);
    i = gmrEnumGetIndex(a);
    cfgSetInt("Video", "VIDEO_TexQual", gmrEnumGetValue(a, i));
    logLevel(5, "RACE: pause: texture quality choice %i at the start, %i now\n", s_texChoice, i);  /* (rebuild only) */
    s_texChoice = s_texChoice != i;
    gmrVideoQuality();                  /* 0x4acec0: the switches derived from RenderQual / SFXQual */
    cfgSetInt("Cockpit", "DirectArrow", gmrEnumGetIndex(gmpGroupFind(g, 0, ID_ARROWS)));
    cfgSetInt("Cockpit", "ShowMap", gmrEnumGetIndex(gmpGroupFind(g, 0, ID_MAP)));
    cfgSetInt("Cockpit", "ShowList", gmrEnumGetIndex(gmpGroupFind(g, 0, ID_LIST)));
    cfgSetInt("Sound", "SoundVolume", gmrSliderGet(gmpGroupFind(g, 0, ID_VOLUME)));
    cfgSetInt("Sound", "SoundBkVolume", gmrSliderGet(gmpGroupFind(g, 0, ID_BKVOLUME)));
    a = gmpGroupFind(g, 0, ID_JOYSENS);
    if (a && a->magic == GMP_MAGIC && (a->flags & GMPA_SELECTABLE))
        cfgSetInt("Input", "Joy1Sens", gmrSliderGet(a));
    a = gmpGroupFind(g, 0, ID_JOYDZONE);
    if (a && a->magic == GMP_MAGIC && (a->flags & GMPA_SELECTABLE))
        cfgSetInt("Input", "Joy1DZone", gmrSliderGet(a));
    logLevel(5, "RACE: pause: settings applied (in memory only)\n");
}

/* @ 0x4c87b0  GMP_NOTIFY: the live settings, or a button (the menu fades out, then 0x26b with it) */
static void pauseNotify(GMPGROUP *g, GMPADDR *from)
{
    int id = from ? from->nmb : 0, v;
    switch (id) {
    case ID_GAMMA:                      /* 0x4ace80: with Gamma_Changes, the gamma v / 100 */
        v = gmrSliderGet(from);
        if (cfgInt(NULL, "Gamma_Changes", 0))
            rhwSetGamma((float)((double)v * (double)0.01f));
        break;
    case ID_VOLUME:
        sndSetMaster(((float)gmrSliderGet(from) - 100.0f) * 0.2f);
        break;
    case ID_BKVOLUME:
        musicSetVolume((float)gmrSliderGet(from) - 100.0f);
        break;
    case ID_APPLY:
    case ID_ABORT:
    case ID_RESET:
    case ID_RACEAGAIN:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, (void *)(INT_PTR)id);
        break;
    }
}

/* @ 0x4c77f0  Apply (and Esc): back to the race; a changed texture quality reloads the textures and pauses */
static void pauseApply(GMPGROUP *g)
{
    gmpPopScreen(g, 1, 1, 1);
    if (s_texChoice) {
        gmrVideoQuality();              /* 0x4acec0 */
        logLevel(5, "RACE: pause: texture quality changed, the textures again (0x48f130(1))\n");
        gmHardware(1);
        if ((g_gameFlags & 0x20) && gmRaceScreen())     /* (from: NULL - the menu's address is gone; the
                                                         * original passes it, the race screen does not read it) */
            gmpGroupSendMsg(gmRaceScreen(), 0x27d, NULL, NULL);
    }
}

/* @ 0x4c7840  Abort: the level is unloaded (the network's message and 0x4a7b20 .. are left out here) */
static void pauseAbort(GMPGROUP *g)
{
    gmpPopScreen(g, 1, 1, 1);
    if (g_gameFlags & 0x20) {
        logLevel(5, "RACE: pause: abort, the level is unloaded (nothing is saved)\n");
        gmUnload(3);
    }
}

/* @ 0x4c7790  Reset to track: the player's car back to the track (0x4f6c60); in the modes 2 / 3 0x4f6b50, which
 * acts only in a network / ghost race (racersGhostReset: the car back to its start, the recording and the ghosts
 * restarted) */
static void pauseReset(GMPGROUP *g)
{
    int mode = gsGetMode();
    gmpPopScreen(g, 1, 1, 1);
    if (!racersPlayerCar(0))
        return;
    if (mode == 2 || mode == 3) {
        racersGhostReset(0);            /* 0x4f6b50 (src\game\racers.c) */
        return;
    }
    racersPlayerResetByHand(0);
    logLevel(5, "RACE: pause: the player's car reset by hand (0x4f6c60)\n");
}

/* @ 0x4c78d0  Race again: the race reset (the network modes' message box is not rebuilt) */
static void pauseRaceAgain(GMPGROUP *g)
{
    gmpPopScreen(g, 1, 1, 1);
    logLevel(5, "RACE: pause: race again, broadcast 0x27e\n");
    gmpBroadcastMsg(0x27e, NULL, 0x20);
}

/* @ 0x4c73d0  the pause menu's handler (on 0x4de690, gmrRaceDialogProc); 0 stops the message */
int racePauseHandler(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    int p[2];
    switch (msg) {
    case GMP_INIT_DIALOG:               /* (the network modes' check of the top screen is not rebuilt) */
        gmsiSetMode(1);
        if (!pauseBuild(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        logLevel(5, "RACE: pause menu on\n");
        return 1;
    case GMP_TERM_DIALOG:
        if (g_gameFlags & 0x20) {
            p[0] = 0, p[1] = 2;
            gmpBroadcastMsg(0x83, p, 0);
            pauseSave(g);
        }
        luaEvPause(0, 0);               /* (modern Lua: onResume) */
        return 1;
    case GMP_RENDER:
        r2dRect(s_full, 0x5f000000u, 4);
        gmpGroupBroadcast(g, 0x265, NULL, 0, g->addr);
        return 1;
    case GMP_NOTIFY:
        pauseNotify(g, from);
        return 1;
    case 0x8c:                          /* Esc: as Apply */
        if (inpFired((const INPUTMAP *)param, INP_ESC)) {
            gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, (void *)(INT_PTR)ID_APPLY);
            return 0;
        }
        return 1;
    case 0x26b:                         /* the menu has faded out: the button's action */
        switch ((int)(INT_PTR)param) {
        case ID_APPLY:
            pauseApply(g);
            return 0;
        case ID_ABORT:
            pauseAbort(g);
            return 0;
        case ID_RESET:
            pauseReset(g);
            return 0;
        case ID_RACEAGAIN:
            pauseRaceAgain(g);
            return 0;
        }
        return 1;
    }
    return 1;
}

/* the race screen's Esc (0x4c91e7): the quick pause ends, else 0x83 {1, 2} and the pause menu (flags 4: gmp idle
 * while it is on; the network modes 7 / 8 push it with 0 and do not pause) */
void racePauseOpen(void)
{
    int p[2], mode = gsGetMode();
    if (s_quick) {
        racePauseQuick(0);
        return;
    }
    p[0] = 1, p[1] = 2;
    gmpBroadcastMsg(0x83, p, 0);
    gmpPushScreen(gmrRaceDialogProc, (void *)racePauseHandler, mode >= 7 && mode <= 8 ? 0 : 4);
    luaEvPause(1, 0);                   /* (modern Lua: onPause("menu")) */
}
