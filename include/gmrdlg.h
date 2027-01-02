/* The menus' dialog screens (src\game\gmrdlg.c) and the menu screens built on them. */
#ifndef GMRDLG_H
#define GMRDLG_H

#include <windows.h>
#include "gmp.h"

int gmrDialogProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);      /* 0x4de310 */
int gmrRaceDialogProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);  /* 0x4de690 */
int gmrEngineDialogProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self); /* 0x48eae0 */
int gmrMessageBox(GMPGROUP *g, UINT_PTR text, UINT_PTR yes, UINT_PTR no, int yesId);      /* 0x4cb930 */
/* (modern, 2026-12-10) the top screen is the message box asked with text 	ext (chat.c: the race's chat shows over
 * the network start's sync box) */
int gmrMessageBoxTopIs(UINT_PTR text);
/* Literal text, with the result delivered to the caller instead of sending 0x266 to the menu underneath.
 * The result storage must outlive the box. 0 pending, 1 yes, -1 no, -2 dismissed externally. */
GMPGROUP *gmrMessageBoxResult(const char *text, const char *yes, const char *no, int *result);
/* (modern, 2026-12-10) the next gmrMessageBox is not drawn and makes no sound (its wait, answer and Esc stay) */
void gmrMessageBoxHidden(void);
GMPPROC gmrDialogHandler(GMPGROUP *g);  /* rebuild only (modern Lua onMenu): a dialog screen's handler, NULL */
int gmrDialogTimer(GMPGROUP *g, float time, int msg, void *param, int endMsg, void *endParam);  /* 0x4deb70 */
void gmrDialogHeader(GMPGROUP *g, UINT_PTR title, int titleId, UINT_PTR btn, int btnId, UINT_PTR back,
                     int backId);                                                          /* 0x4de840 */
int gmrDialogButton(GMPGROUP *g, int slot, UINT_PTR text, int id, int selectable, int alt, int radio); /* 0x4de9b0 */
int gmrDialogButtonAt(GMPGROUP *g, int slot, const float *rect, UINT_PTR text, int id);   /* rebuild only */
GMPADDR *gmrDialogSlotButton(GMPGROUP *g, int slot);                                    /* 0x4dea80 */
int gmrDialogSelectTab(GMPGROUP *g, int slot);                                          /* 0x4dea40 */
GMPADDR *gmrDialogHeaderButton(GMPGROUP *g);                                            /* 0x4dead0 */
GMPADDR *gmrDialogBackButton(GMPGROUP *g);                                              /* 0x4deb20 */

/* menu screens */
int gmrDialogLayout(GMPADDR *a, const char *section, const char *key);                  /* 0x4dec10 */
int gmrDialogEnumLayout(GMPADDR *a, const char *section, const char *key);              /* 0x4ded60 */
void gmrDialogLinkColor(GMPGROUP *g, int focus, int id);                                /* 0x4dede0 */
int menuRaceSumProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);   /* 0x4d3530 */
int menuMapInfoProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);   /* 0x4cab20 */
int menuTrackStatProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self); /* 0x4d8160 */
int gmrPlayerCardCreate(GMPGROUP *g);                                                   /* 0x4a7050 */
int gmrPlayerCardDestroy(GMPGROUP *g);                                                  /* 0x4a7590 */
int gmrPlayerCardLayout(GMPGROUP *g);                                                   /* 0x4a7680 */
struct PLAYER;
int gmrPlayerCardSet(GMPGROUP *g, struct PLAYER *p, int greeting);                      /* 0x4a7260 */
void gmrBeamsMove(float dt);
int gmrRule(const float *r, unsigned color, int width, unsigned side);                 /* 0x4ac7f0 */
void gmrDrawTitle(UINT_PTR text);                                                       /* 0x4ad0e0 */                                                             /* 0x4dd59b */
int menuMainProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);       /* 0x4c9610 */
int menuOptionsProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);    /* 0x4d1a80 */
int menuQuickProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);      /* 0x4d2df0 */
int menuMainStartShots(void);                                                           /* 0x4ca800 */
int menuQuickDevStart(int track, int car);  /* rebuild only (developer mode -tracks / `track`, menuquick.c) */
typedef struct MENUSHOTS {          /* the main menu's shots and car, shared with the Multiplayer screen */
    float time;                     /* 0x14a4b4c seconds of the current shot */
    int shot;                       /* 0x14a4b50 the shot of the track, 0 .. 3 */
    int track;                      /* 0x14a4b54 */
    int car;                        /* 0x14a4b58 the car shown, 0 .. 2 */
    int index;                      /* 0x14a4b5c in the list: track * 4 + shot */
    int carShown;                   /* 0x14a4b60 the car instead of the shots */
} MENUSHOTS;
extern MENUSHOTS g_menuShots;
/* the split screen's menus (src\game\menumulti.c) */
int menuMultiProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);      /* 0x4cda30 */
int menuTwoPlayersProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self); /* 0x4d8e30 */
int menuTwoSetupProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);   /* 0x4bfb90 */
int gmrPlayerCardShow(GMPGROUP *g, struct PLAYER *p, int greeting, int big);            /* 0x4a7280 */
int menuTestPage(int first, int last);  /* rebuild-only test aid RCCARSRE_PAGE (menumain.c): the first page */
int menuPlayerProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);     /* 0x4d1d10 */
int menuNewPlayerProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);  /* 0x4d2a10 */
int menuCreditsProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);    /* 0x4c3f50 */
int optInputProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);      /* 0x4c2500 */
int optCtrlProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);       /* 0x4c2f70 */
int optSoundProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);      /* 0x4d77b0 */
int optVideoProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);      /* 0x4c6280 */
int optAdvVideoProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);   /* 0x4c6300 */
int optCockProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);       /* 0x4c1ae0 */
int optChatProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);       /* 0x4bf770 */
int optVisualProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self);     /* (restored, menuoptvis.c) */
int optVisualOwns(const char *key);     /* (restored) a Video/VIDEO_* switch of the Visual options page */
void gmrVideoGamma(int v);                                                              /* 0x4ace80 */
void gmrVideoQuality(void);                                                             /* 0x4acec0 */
int menuGhostProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);      /* 0x4d3100 */
int menuGarageProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);     /* 0x4c6000 */
int raceButtonState(GMPGROUP *g);                                                       /* 0x4c9f70 */
int menuChampProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);      /* 0x4be260 */
int menuChampRaceShow(void);        /* the pre-race screen 0x4c04d0 on 0x4de690 (src\game\menuchrace.c) */
/* the championship won (src\game\menuchampwin.c): the champion's screen and the in-race dialog of ChampionshipWin */
int menuChampWinProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);   /* 0x4c14b0 */
int champWinShow(void);             /* script opcode 32 ShowWin: 0x4c1420 pushed */
void champWinHide(void);            /* script opcode 33 HideWin: the top screen popped */
/* the car preview block of the garage (and later the multiplayer screens): `&APV` 0xbb9 and `&STT` 0xbb8 / 0xbba /
 * 0xbbb / 0xbbc (src\game\menugarage.c) */
struct PLAYER;
int gmrCarsCommCreate(GMPGROUP *g, struct PLAYER *p, int car, int screen);              /* 0x49ee40 */
int gmrCarsCommSet(GMPGROUP *g, struct PLAYER *p, int car, int grey);                   /* 0x49ee90 */
int gmrCarsCommGrey(GMPGROUP *g, int grey);                                             /* 0x49f170 */
int gmrCarsCommDestroy(GMPGROUP *g);                                                    /* 0x49f210 */
int gmrCarsCommWidgets(GMPGROUP *g, int screen);                                        /* 0x49ee70 */
int gmrCarsCommParts(GMPGROUP *g, int car, int engine, int booster, int tires, int paint, int grey); /* 0x49efd0 */
int gmrCarsCommShow(GMPGROUP *g, int on);                                               /* 0x49f780 */
/* modern, not in the original ([Mods] ModsMenu): the main menu's Mods screen (src\game\menumods.c) */
int menuModsProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);
UINT_PTR menuModsLabel(void);       /* "Mods" in the game's language */
int menuModsOpen(void);             /* the Mods screen is open, perhaps under its Settings page */
int menuModsTestReenter(float dt);  /* test aid RCCARSRE_MODSTEST: the main menu opens the Mods screen again */
/* modern, the Mods screen's per-mod Settings page of the Lua options (src\game\menumodopts.c) */
int menuModOptsProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self);
void menuModOptsFor(const char *name, int zip);     /* the mod the page is for, before it is pushed */
int menuModOptsAvailable(const char *name, int zip); /* the mod's scripts run and declared options */

#endif
