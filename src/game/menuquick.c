/* The Quick race screen (handler 0x4d2df0, opened by the main menu's Race and Quick race buttons): the "Quick
 * race" header with the Race button (0x709) and the way back to the main menu (0x70a), and four tab buttons: Race
 * summary (0x70b), Map and info (0x70c) and Track stats (0x70d) are pages (handlers 0x4d3530, 0x4cab20, 0x4d8160
 * in table 0x56dcb8 by button id) that get every message of the screen; Garage (0x70e) opens its own screen
 * (0x4c6000). Race fades the page out (0x270), checks the choices (0x4e0520; a message box when they do not
 * fit), slides the screen out (0x268) and starts the race (0x26d): the track's level with its "RaceEntry".
 * Rebuilt: the screen, the tabs, the start, the Race summary page (src\game\menuracesum.c), Map and info
 * (src\game\menumapinfo.c), Track stats (src\game\menutrackstat.c) and the garage (src\game\menugarage.c). */
#include <stdlib.h>
#include "gm.h"
#include "modtracks.h"
#include "gmp.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "gameinfo.h"
#include "gminput.h"
#include "players.h"
#include "race.h"
#include "gmload.h"
#include "music.h"
#include "gmr.h"
#include "luamode.h"
#include "modcars.h"

#define QR_FIRST 0x70b                  /* the page tabs 0x70b .. 0x70d */
#define QR_LAST 0x70d

static int s_page;                      /* 0x14a5c5c */

/* the pages (table 0x56dcb8: 0x4d3530 Race summary, 0x4cab20 Map and info, 0x4d8160 Track stats) */
static int pageProc(int page, int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    if (page == 0x70b)
        return menuRaceSumProc(msg, from, param, g, self);
    if (page == 0x70c)
        return menuMapInfoProc(msg, from, param, g, self);
    if (page == 0x70d)
        return menuTrackStatProc(msg, from, param, g, self);
    return 1;
}

/* @ 0x4c9f70  the Race button only when the player may race the chosen track with the chosen car (also the
 * championship's, menuchamp.c) */
int raceButtonState(GMPGROUP *g)
{
    int mode = gsGetMode(), track, car;
    GMPADDR *b;
    PLAYER *p;
    if (!g || !(b = gmrDialogHeaderButton(g)) || (track = gsGetTrack()) < 0 || (track > 9 && !modTrackValid(track)) ||
        (car = gsGetCar()) < 0 || car > 2)
        return 0;
    if (mode == 7 || mode == 8)
        return 1;
    if (!(p = plrGetCurrent()))
        return 0;
    if (mode != 2 && mode != 3)     /* (modern, Lua API 1.15: a chosen look sold in the garage must be bought) */
        gmpGroupSetSelectable(g, b, modGarageCarOwned(p, car) && plrTrackOpen(p, track));
    else
        gmpGroupSetSelectable(g, b, plrTrackOpen(p, track));
    return 1;
}

/* @ 0x4d3420  GMP_NOTIFY: Race (with the race button's press sound), back, another page, the garage */
static int quickNotify(GMPGROUP *g, GMPADDR *from)
{
    int id = from ? from->nmb : 0;
    switch (id) {
    case 0x709:
        gmrDialogTimer(g, 1.0f, 0x270, NULL, 0x271, (void *)(INT_PTR)-1);
        gmrPlaySound(5, id);
        break;
    case 0x70a:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
        break;
    case 0x70b:
    case 0x70c:
    case 0x70d:
        if (id != s_page && s_page >= QR_FIRST && s_page <= QR_LAST)
            gmrDialogTimer(g, 0.5f, 0x270, NULL, 0x271, (void *)(INT_PTR)id);
        break;
    case 0x70e:                         /* slide out, then 0x26a opens the garage screen 0x4c6000 */
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26a, (void *)menuGarageProc);
        break;
    }
    return 1;
}

/* 0x26d: the race starts: the track's level with the race entry, the player's laps */
static void startRace(void)
{
    char level[0x20];
    PLAYER *p;
    const char *force = getenv("RCCARSRE_TRACK");
    s_page = 0;
    if (force && force[0] >= '0' && force[0] <= '9' && !force[1]) {
        /* rebuild only, a test aid (default off): RCCARSRE_TRACK=<0 .. 9> races that track (0 beach_1, 1 country_3,
         * 2 beach_3, 3 urban_2, 4 country_2, 5 beach_2, 6 urban_1, 7 country_1, 8 country_4, 9 beach_4) whatever
         * the page chose, locked or not */
        gsSetTrack(force[0] - '0');
        logMsg("Quick race: RCCARSRE_TRACK: track %i", gsGetTrack());
    }
    force = getenv("RCCARSRE_CAR");
    if (force && force[0] >= '0' && force[0] <= '2' && !force[1]) {
        /* rebuild only, a test aid (default off): RCCARSRE_CAR=<0 .. 2> gives the player that car (0 Overkill, 1 Buggy,
         * 2 Hummer) for this race whatever the page chose (the profile's choice is not saved by it) */
        gsSetCar(force[0] - '0');
        logMsg("Quick race: RCCARSRE_CAR: car %i", gsGetCar());
    }
    force = getenv("RCCARSRE_SKILL");
    if (force && force[0] >= '0' && force[0] <= '3' && !force[1]) {
        /* rebuild only, a test aid (default off): RCCARSRE_SKILL=<0 .. 3> races at that difficulty (it decides which
         * AI racers take part, racersAiInRace) whatever the page chose; not saved */
        gsSetValue(force[0] - '0');
        logMsg("Quick race: RCCARSRE_SKILL: difficulty %i", gsGetValue());
    }
    modeRaceBegin();                    /* (modern game modes: the Mode chooser's mode, the test aid RCCARSRE_MODE) */
    trackInfo(gsGetTrack(), NULL, level, NULL, NULL, NULL);
    gmpCloseScreens(0);
    gmsiSetMode(2);                     /* 0x4e5070(2); the race's keyboard layouts and joysticks (Input
                                         * KbdJoy1 / Player1Layout ...) come with the race controls */
    musicStop();
    if ((p = plrGetCurrent()) != NULL)
        p->laps = gsGetLaps();
    gmLoadMap(level, "RaceEntry");
}

/* rebuild only (the developer mode's -tracks and `track`, src\modern\devmode.c): a Quick race (mode 1) on the track
 * with the car (-1: the current choice, the profile's), started as the Race button's 0x26d does (startRace) without
 * the screens; after it the menus come back as after any Quick race (mapevent.c 0x4e0930). 0: no player chosen. */
int menuQuickDevStart(int track, int car)
{
    if (!plrGetCurrent() || track < 0 || (track > 9 && !modTrackValid(track)))
        return 0;
    gsSetMode(1);
    if (getenv("RCCARSRE_GHOSTMODE") && getenv("RCCARSRE_GHOSTDEV")) {
        /* rebuild only, a test aid (default off): RCCARSRE_GHOSTDEV=1 makes the developer start a Ghost race as the
         * Ghost race screen's 0x26d does (RCCARSRE_GHOSTMODE 0 Usual: flag 0x40, mode 2; 1 Multicar: 0x80, 3) */
        if (atoi(getenv("RCCARSRE_GHOSTMODE")) == 0) {
            g_gameFlags |= 0x40;
            gsSetMode(2);
        } else {
            g_gameFlags |= 0x80;
            gsSetMode(3);
        }
        logMsg("Ghost race: developer start, mode %i", gsGetMode());
    }
    gsSetTrack(track);
    if (car >= 0 && car <= 2)
        gsSetCar(car);
    logMsg("Quick race: developer start, track %i, car %i", gsGetTrack(), gsGetCar());
    if (getenv("RCCARSRE_SRAND")) {     /* rebuild only, a test aid (default off): the CRT's rand() seeded here, so
                                         * two runs (the renderer comparisons) race the same */
        srand((unsigned)atoi(getenv("RCCARSRE_SRAND")));
        logMsg("Quick race: RCCARSRE_SRAND %s", getenv("RCCARSRE_SRAND"));
    }
    startRace();
    return 1;
}

/* @ 0x4d3100  the Ghost race screen (the main menu's 0x645): the Quick race screen's tabs and pages (the Race
 * summary page shows the ghost race's type, Player / GhostMode: 0 "Usual" -> mode 2 and game flag 0x40, 1
 * "Multicar" -> mode 3 and flag 0x80), header "Ghost race" (0x2742); its start takes no laps from the profile.
 * The ghost cars, their recording and the records (Saves\GhostRecords\*.scg) are src\game\racers.c / ghost.c. */
int menuGhostProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    char level[0x20];
    int ghost = 0;
    switch (msg) {
    case GMP_INIT_DIALOG:
        gmrDialogHeader(g, 0x2742, 0x708, 0x2717, 0x709, 0x2716, 0x70a);
        gmrDialogButton(g, 0, 0x271f, 0x70b, 1, 0, 1);
        gmrDialogButton(g, 1, 0x2720, 0x70c, 1, 0, 1);
        gmrDialogButton(g, 2, 0x2721, 0x70d, 1, 0, 1);
        gmrDialogButton(g, 3, 0x2744, 0x70e, 1, 0, 0);
        gsSetMode(2);
        s_page = menuTestPage(QR_FIRST, QR_LAST);   /* (QR_FIRST; the test aid RCCARSRE_PAGE) */
        gmrDialogSelectTab(g, s_page - QR_FIRST);
        break;
    case GMP_TERM_DIALOG:
        menuMainStartShots();
        break;
    case GMP_NOTIFY:
        if (!quickNotify(g, from))
            return 0;
        break;
    case 0x26a:
        if (param)
            gmpPushScreen(gmrDialogProc, param, 6);
        break;
    case 0x266:
        pageProc(s_page, GMP_INIT_DIALOG, NULL, NULL, g, self);
        break;
    case 0x26b:
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    case 0x26d:                         /* the race: the ghost type's mode and flag, the track's level */
        s_page = 0;
        trackInfo(gsGetTrack(), NULL, level, NULL, NULL, NULL);
        cfgGetInt("Player", "GhostMode", &ghost);
        if (getenv("RCCARSRE_GHOSTMODE"))   /* (rebuild-only test aid: 0 Usual, 1 Multicar) */
            ghost = atoi(getenv("RCCARSRE_GHOSTMODE"));
        if (ghost == 0) {
            g_gameFlags |= 0x40;
            gsSetMode(2);
        } else {
            g_gameFlags |= 0x80;
            gsSetMode(3);
        }
        gmpCloseScreens(0);
        gmsiSetMode(2);
        musicStop();
        logLevel(2, "Ghost race: mode %i on %s\n", gsGetMode(), level);
        gmLoadMap(level, "RaceEntry");
        break;
    case 0x271:
        pageProc(s_page, GMP_TERM_DIALOG, NULL, NULL, g, self);
        if ((INT_PTR)param == -1) {
            if (!raceVerify())
                gmrMessageBox(g, 0x2a83, 10000, 0, 0x26c);
            else
                gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26d, NULL);
        } else {
            s_page = (int)(INT_PTR)param;
            pageProc(s_page, GMP_INIT_DIALOG, NULL, NULL, g, self);
            gmrDialogSelectTab(g, s_page - QR_FIRST);
        }
        break;
    case 0x279:
        raceButtonState(g);
        break;
    }
    if (s_page > 0x70a && s_page < 0x70e)
        pageProc(s_page, msg, from, param, g, self);
    return 1;
}

/* @ 0x4d2df0 */
int menuQuickProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    switch (msg) {
    case GMP_INIT_DIALOG:
        gmrDialogHeader(g, 0x271e, 0x708, 0x2717, 0x709, 0x2716, 0x70a);
        gmrDialogButton(g, 0, 0x271f, 0x70b, 1, 0, 1);
        gmrDialogButton(g, 1, 0x2720, 0x70c, 1, 0, 1);
        gmrDialogButton(g, 2, 0x2721, 0x70d, 1, 0, 1);
        gmrDialogButton(g, 3, 0x2744, 0x70e, 1, 0, 0);
        if (plrGetCurrent())
            gsSetMode(1);
        s_page = menuTestPage(QR_FIRST, QR_LAST);   /* (QR_FIRST; the test aid RCCARSRE_PAGE) */
        gmrDialogSelectTab(g, s_page - QR_FIRST);
        break;
    case GMP_TERM_DIALOG:
        menuMainStartShots();
        break;
    case GMP_NOTIFY:
        if (!quickNotify(g, from))
            return 0;
        break;
    case 0x26a:                         /* after sliding out: the next screen (the garage) */
        if (param)
            gmpPushScreen(gmrDialogProc, param, 6);
        break;
    case 0x266:                         /* the message box closed: the page again */
        pageProc(s_page, GMP_INIT_DIALOG, NULL, NULL, g, self);
        break;
    case 0x26b:                         /* back to the main menu */
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    case 0x26d:
        startRace();
        break;
    case 0x271:                         /* the page faded out: Race (-1) or the next page */
        pageProc(s_page, GMP_TERM_DIALOG, NULL, NULL, g, self);
        if ((INT_PTR)param == -1) {
            if (!raceVerify())
                gmrMessageBox(g, 0x2a83, 10000, 0, 0x26c);
            else
                gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26d, NULL);
        } else {
            s_page = (int)(INT_PTR)param;
            pageProc(s_page, GMP_INIT_DIALOG, NULL, NULL, g, self);
            gmrDialogSelectTab(g, s_page - QR_FIRST);
        }
        break;
    case 0x279:                         /* the pages' choices changed */
        raceButtonState(g);
        break;
    }
    if (s_page > 0x70a && s_page < 0x70e)
        pageProc(s_page, msg, from, param, g, self);
    return 1;
}
