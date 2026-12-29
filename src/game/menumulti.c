/* The split screen's menus:
 *  - the main menu's Multiplayer screen (handler 0x4cda30, opened by its 0x64a): the "Multiplayer" header (0x2793,
 *    its big button 0xed9 not selectable, Back 0xeda), the buttons Create game (0xedb -> 0x4ce4e0), Join game
 *    (0xedc -> 0x4cfa60) and Two players (0xedd -> 0x4d8e30), the current player's small card, and the main menu's
 *    tracks' shots / turning car (`&SHS` 0xede, `&APV` 0xedf, texts 0xee0 / 0xee1; places from
 *    Settings\dlgMULTIPLAYER.ini; the main menu's shot state 0x14a4b4c .. 0x14a4b60 is shared);
 *  - the "Two players" screen (0x4d8e30): header 0x2792 with Next (0x1069 -> 0x4bfb90) and Back (0x106a), the tabs
 *    Race summary (0x106b, page 0x4d90e0), Game controls (0x106c = Options' Input devices page 0x4c2500) and
 *    Customize controls (0x106d = 0x4c2f70); the current page 0x14aa158 gets every message of the screen. Its INIT
 *    reads the TwoPlayers config (0x4a4e50) and sets mode 9 (TwoPlayers/lagType 2, fixed laps) or 10 (distance lag);
 *    its TERM writes the config back (0x4a4f40);
 *  - the Race summary page (0x4d90e0 .. 0x4d9ab0, Settings\dlgTWOPLAYERS_RACESUM.ini): race mode (`&ENM` 0x1324:
 *    Fixed laps 2 / Dist lag 1) with its explanation, total laps (0x1325: 1 .. 5) or max lag (0x1326: 200 / 400 /
 *    600 m), the track (0x1328, any of the ten, with its shot 0x1327, name 0x1329 and description 0x132a);
 *  - the players' set-up screen (0x4bfb90, Settings\dlgTWOPLAYERS_CHOOSE2CARS.ini): for each player the car
 *    (0x15eb / 0x15ec), booster, engine and tires levels (0x15e5 .. 0x15ea: default, level 1 .. 3, no garage or
 *    cash), the Next skin button (0x15e3 / 0x15e4) and the turning car (`&APV` 0xbbd / 0xbbf, the second set of menu
 *    cars, 0x49f290 .. 0x49f660, Settings\dlgCARSCOMM_SPLIT.ini); its Race (0x15e1) loads the track with "2PLEntry".
 * The network screens behind Create game / Join game (0x4ce4e0, 0x4cfa60) are src\game\menunet.c. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gamefont.h"
#include "gameinfo.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "gmrapv.h"
#include "gminput.h"
#include "carsetup.h"
#include "players.h"
#include "settings.h"
#include "gmload.h"
#include "music.h"
#include "gmr.h"
#include "r3dscene.h"
#include "r3dobj.h"
#include "rhw.h"
#include "gmnet.h"

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

typedef struct LAYOUTKEY {          /* 0x10 bytes: id, class, key, title text */
    int id;
    unsigned cls;
    const char *key;
    unsigned text;
} LAYOUTKEY;

static GMPADDR *member(GMPGROUP *g, unsigned cls, int id, unsigned flags, const float *r)
{
    GMPADDR *a = gmpGroupCreateMember(g, cls, id, flags);
    gmpSetRect(a, r);
    return a;
}

/* the selectable flag set or cleared in place (the original's `or / and [addr + 0xc], 0x2000`) */
static void setSelectableFlag(GMPADDR *a, int on)
{
    if (!a || a->magic != GMP_MAGIC)
        return;
    if (on)
        a->flags |= GMPA_SELECTABLE;
    else
        a->flags &= ~GMPA_SELECTABLE;
}

/* rebuild only, a test aid (default off): RCCARSRE_SPLIT=<n> walks the split screen's menus by themselves, one
 * step a second (no key or mouse input): the main menu presses Multiplayer, then 1 the Multiplayer screen presses
 * Two players and stops, 2 also the Two players screen presses Next, 3 also the set-up screen presses Race (the
 * split-screen race starts). RCCARSRE_SPLITMODE=9 / 10 picks the race mode at the start, RCCARSRE_TRACK the track. */
static int splitTest(int stage, float *wait)
{
    const char *v = getenv("RCCARSRE_SPLIT");
    if (!v || atoi(v) < stage || *wait < 0.0f)
        return 0;
    if ((*wait += g_gmp.dt) < 1.0f)
        return 0;
    *wait = -1.0f;
    logMsg("RCCARSRE_SPLIT: step %i", stage);
    return 1;
}

/* =========================== the Multiplayer screen (0x4cda30) =========================== */

#define MP_TITLE 0xed8
#define MP_RACE 0xed9
#define MP_BACK 0xeda
#define MP_CREATE 0xedb
#define MP_JOIN 0xedc
#define MP_TWO 0xedd
#define MP_SHOTS 0xede
#define MP_CAR 0xedf
#define MP_HEADER 0xee0
#define MP_INFO 0xee1

static const LAYOUTKEY s_multiKeys[] = {        /* 0x56f410 */
    {MP_SHOTS, GMR_SHS, "shotListTracks", 0}, {MP_CAR, GMR_APV, "animPrevCar", 0},
    {MP_HEADER, GMR_STT, "staticInfoHeader", 0}, {MP_INFO, GMR_STT, "staticInfo", 0}, {0, 0, NULL, 0}};
static const float s_multiUV[4] = {0.109375f, 0.203125f, 0.890625f, 0.79296875f};     /* 0x56f460 */

static char s_mpTrackName[0x20];    /* 0x14a4f0c */
static char s_mpTrackInfo[0x100];   /* 0x14a4dec */
static char s_mpCarName[0x20];      /* 0x14a4eec */
static char s_mpCarInfo[0x100];     /* 0x14a4f2c */

/* @ 0x4ce3d0  the track's name and description under the shots */
static int multiTrackTexts(GMPGROUP *g, int track, int shot)
{
    GMPADDR *a;
    if (!g || track < 0 || track >= 10 || shot < 0 || shot >= 4)
        return 0;
    trackInfo(track, s_mpTrackName, NULL, NULL, NULL, s_mpTrackInfo);
    if (!(a = gmpGroupFind(g, GMR_STT, MP_HEADER)))
        return 0;
    gmrStaticSetText(a, (UINT_PTR)s_mpTrackName);
    if (!(a = gmpGroupFind(g, GMR_STT, MP_INFO)))
        return 0;
    gmrStaticSetText(a, (UINT_PTR)s_mpTrackInfo);
    return 1;
}

/* @ 0x4ce460  the car's name and description */
static int multiCarTexts(GMPGROUP *g, int car)
{
    GMPADDR *a;
    if (!g || car < 0 || car >= 0x19)
        return 0;
    carInfo(car, s_mpCarName, NULL, NULL, NULL, s_mpCarInfo);
    if (!(a = gmpGroupFind(g, GMR_STT, MP_HEADER)))
        return 0;
    gmrStaticSetText(a, (UINT_PTR)s_mpCarName);
    if (!(a = gmpGroupFind(g, GMR_STT, MP_INFO)))
        return 0;
    gmrStaticSetText(a, (UINT_PTR)s_mpCarInfo);
    return 1;
}

/* @ 0x4ce1e0  the places from Settings\dlgMULTIPLAYER.ini, the strips beside the shots */
static int multiLayout(GMPGROUP *g)
{
    const LAYOUTKEY *t;
    float r[4], left[4], right[4], space;
    GMPADDR *shots;
    int v;
    for (t = s_multiKeys; t->key; t++) {
        GMPADDR *a = gmpGroupFind(g, t->cls, t->id);
        if (!a || !gmrDialogLayout(a, "dlgMULTIPLAYER", t->key))
            return 0;
    }
    shots = gmpGroupFind(g, GMR_SHS, MP_SHOTS);
    gmpGetRect(shots, r);
    if (!setGetInt("dlgMULTIPLAYER", "shotListTracksBoundL", &v))
        return 0;
    left[0] = (float)v * 0.00125f;
    if (!setGetInt("dlgMULTIPLAYER", "shotListTracksBoundR", &v))
        return 0;
    right[2] = (float)v * 0.00125f;
    if (!setGetInt("dlgMULTIPLAYER", "shotListTracksBoundUp", &v))
        return 0;
    left[1] = right[1] = (float)v * 0.0016666667f;
    if (!setGetInt("dlgMULTIPLAYER", "shotListTracksBoundSY", &v))
        return 0;
    left[3] = right[3] = (float)v * 0.0016666667f + left[1];
    if (!setGetInt("dlgMULTIPLAYER", "shotListTracksBoundSpace", &v))
        return 0;
    space = (float)v * 0.00125f;
    left[2] = r[0] - space;
    right[0] = r[2] + space;
    gmrShotListSetStrips(shots, left, right, 0.1275f, space);
    return 1;
}

/* the turning car instead of the shots (0x4cdda0 / 0x4cda30's timer) */
static void multiShowCar(GMPGROUP *g, GMPADDR *shots)
{
    GMPADDR *apv;
    int car = g_menuShots.car;
    gmrShotListHideMain(shots, 1);
    apv = gmpGroupFind(g, GMR_APV, MP_CAR);
    gmrApvHide(apv, 0);
    carSetup(1, -1, g_menuCar[car], g_menuCar[car], car, 0, 0, 0, 0);
    gmrApvSet(apv, g_menuCar[car], g_menuCam[car]);
    multiCarTexts(g, car);
}

/* the shots again */
static void multiShowShots(GMPGROUP *g, GMPADDR *shots)
{
    gmrShotListHideMain(shots, 0);
    if (!gmrShotListMainShown(shots))
        gmpAnimColor(shots, 3, 0, 0xff, 0.1f, 0, 1);
    gmrApvHide(gmpGroupFind(g, GMR_APV, MP_CAR), 1);
    multiTrackTexts(g, g_menuShots.track, g_menuShots.shot);
}

/* @ 0x4cdda0  the screen's widgets: the player's small card, the shots of the ten tracks (four each), the car
 * preview, the two texts; the header's big button not selectable */
static void multiCreate(GMPGROUP *g)
{
    static const float r0[4] = {0.4375f, 0.645f, 0.68625f, 0.8983333f};
    float r[4], left[4], right[4];
    char name[0x20];
    PLAYER *p = plrGetCurrent();
    GMPADDR *a;
    int t, k;
    gmrPlayerCardCreate(g);
    gmrPlayerCardShow(g, p, 0, 0);
    memcpy(r, r0, sizeof(r));
    a = member(g, GMR_SHS, MP_SHOTS, 6, r);
    gmpSetColor(a, 0xffffffffu);
    gmrShotListSetUV(a, s_multiUV);
    gmrShotListSetExtTex(a, 1);
    gmrShotListSetNoClip(a, 0);
    gmrShotListClear(a);
    for (t = 0; t < 10; t++)
        if (trackShotName(t, 0, name) > 3)
            for (k = 0; k < 4; k++) {
                trackShotName(t, k, name);
                gmrShotListAdd(a, NULL, name, k);
            }
    gmrShotListSelect(a, g_menuShots.index, 0);
    left[0] = kf(0x3d000000), left[1] = kf(0x3f2b851f), left[2] = r[0] - 0.00625f, left[3] = kf(0x3f4bf259);
    right[0] = r[2] + 0.00625f, right[1] = kf(0x3f2b851f), right[2] = kf(0x3f400000), right[3] = kf(0x3f4bf259);
    gmrShotListSetStrips(a, left, right, kf(0x3e028f5c), kf(0x3bcccccd));
    a = member(g, GMR_APV, MP_CAR, 0x1006, r);
    gmrApvSet(a, g_menuCar[0], g_menuCam[0]);
    gmrApvHide(a, 1);
    gmpGetRect(a, r);
    gmpSendMsg(a, GMP_SET_RECT, r, NULL);
    a = member(g, GMR_STT, MP_HEADER, 6, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 2);
    gmrStaticSetLine(a, 0x400000, 0xffffff);
    a = member(g, GMR_STT, MP_INFO, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 1, 0xffffff, 2);
    multiTrackTexts(g, g_menuShots.track, g_menuShots.shot);
    a = gmpGroupFind(g, GMR_SHS, MP_SHOTS);
    if (!g_menuShots.carShown) {
        gmrShotListHideMain(a, 0);
        if (!gmrShotListMainShown(a))
            gmpAnimColor(a, 3, 0, 0xff, 0.1f, 0, 1);
        gmrApvHide(gmpGroupFind(g, GMR_APV, MP_CAR), 1);
        multiTrackTexts(g, g_menuShots.track, g_menuShots.shot);
    } else
        multiShowCar(g, a);
    multiLayout(g);
    gmrPlayerCardLayout(g);
    gmpGroupSetSelectable(g, gmpGroupFind(g, 0, MP_RACE), 0);
}

/* @ 0x4ce100 */
static void multiDestroy(GMPGROUP *g)
{
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_SHS, MP_SHOTS));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_APV, MP_CAR));
    gmrPlayerCardDestroy(g);
}

/* 0x4cda30's GMP_TIMER: the next shot every 4 s; after a track's four the next track and, one time in five while the
 * shots are shown, the car (the same car; else the next car is chosen and the shots stay) */
static void multiTimer(GMPGROUP *g)
{
    GMPADDR *a = gmpGroupFind(g, GMR_SHS, MP_SHOTS);
    if (!a || !gmpIsVisible(a))
        return;
    gmpGetColor(a);
    if (!(g_menuShots.time > -1e-6f))
        return;
    g_menuShots.time += g_gmp.dt;
    if (!(g_menuShots.time > 4.0f) || !(a = gmpGroupFind(g, GMR_SHS, MP_SHOTS)))
        return;
    g_menuShots.index = (g_menuShots.index + 1) % gmrShotListCount(a);
    gmrShotListSelect(a, g_menuShots.index, 1);
    g_menuShots.shot++;
    g_menuShots.time = 0.0f;
    if (g_menuShots.shot != 4)
        return;
    g_menuShots.track = (g_menuShots.track + 1) % 10;
    g_menuShots.shot = 0;
    if (gmrShotListMainShown(a) && rand() % 5 < 1) {
        g_menuShots.carShown = 1;
        multiShowCar(g, a);
        return;
    }
    g_menuShots.carShown = 0;
    g_menuShots.car = (g_menuShots.car + 1) % 3;
    multiShowShots(g, a);
}

/* @ 0x4ce140  the buttons: slide the screen out (0x268), then back (0x26b) or the next screen (0x26a) */
static void multiAction(GMPGROUP *g, int id)
{
    switch (id) {
    case MP_BACK:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
        break;
    case MP_CREATE:                 /* 0x4ce4e0 / 0x4cfa60: the network screens (src\game\menunet.c) */
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26a, (void *)menuNetCreateProc);
        break;
    case MP_JOIN:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26a, (void *)menuNetJoinProc);
        break;
    case MP_TWO:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26a, (void *)menuTwoPlayersProc);
        break;
    }
}

/* @ 0x4cda30 */
int menuMultiProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static float testWait;
    GMPGROUP *g = (GMPGROUP *)user;
    switch (msg) {
    case GMP_NOTIFY:
        multiAction(g, from ? from->nmb : 0);
        return 1;
    case GMP_TIMER:
        multiTimer(g);
        if (splitTest(1, &testWait))
            multiAction(g, MP_TWO);
        menuNetAutoMulti(g);        /* (test aid RCCARSRE_NETAUTO, src/game/menunet.c) */
        return 1;
    case GMP_INIT_DIALOG:
        gmrDialogHeader(g, 0x2793, MP_TITLE, 0x2717, MP_RACE, 0x2716, MP_BACK);
        gmrDialogButton(g, 0, 0x2794, MP_CREATE, 1, 0, 0);
        gmrDialogButton(g, 1, 0x2795, MP_JOIN, 1, 0, 0);
        gmrDialogButton(g, 3, 0x2792, MP_TWO, 1, 0, 0);
        multiCreate(g);
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        multiDestroy(g);
        return 1;
    case 0x26a:                     /* after sliding out: the next screen */
        if (param)
            gmpPushScreen(gmrDialogProc, param, 6);
        return 1;
    case 0x26b:
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    }
    return 1;
}

/* =========================== the Two players screen (0x4d8e30) =========================== */

#define TP_TITLE 0x1068
#define TP_NEXT 0x1069
#define TP_BACK 0x106a
#define TP_FIRST 0x106b             /* the tabs 0x106b .. 0x106d */
#define TP_LAST 0x106d

enum {                              /* the Race summary page */
    TS_MODE = 0x1324, TS_LAPS, TS_LAG, TS_SHOT, TS_TRACK, TS_TRACK_NAME, TS_TRACK_INFO, TS_MODE_NAME, TS_MODE_INFO
};

static const LAYOUTKEY s_sumKeys[] = {          /* 0x56fe70 */
    {TS_MODE, GMR_ENM, "editRaceMode", 0xa730}, {TS_LAPS, GMR_ENM, "editNLaps", 0xa731},
    {TS_LAG, GMR_ENM, "editMaxDist", 0xa732}, {TS_MODE_NAME, GMR_STT, "staticRaceMode", 0},
    {TS_MODE_INFO, GMR_STT, "staticExplain", 0}, {TS_SHOT, GMR_SHS, "shotTrack", 0},
    {TS_TRACK, GMR_ENM, "enumTrack", 0}, {TS_TRACK_NAME, GMR_STT, "staticTrackName", 0},
    {TS_TRACK_INFO, GMR_STT, "staticTrackInfo", 0}, {0, 0, NULL, 0}};
static const float s_sumUV[4] = {0.109375f, 0.203125f, 0.890625f, 0.79296875f};       /* 0x56ff10 */
static const int s_lagMetres[3] = {200, 400, 600};                                   /* 0x56ff20 */
static const int s_fixedLaps[5] = {1, 2, 3, 4, 5};                                   /* 0x56ff2c */

static int s_twoPage;               /* 0x14aa158 */

/* @ 0x4d9970  a choice's items */
static int sumEnumItems(GMPADDR *a)
{
    char text[0x40];
    int i;
    if (!a)
        return 0;
    switch (a->nmb) {
    case TS_MODE:
        gmrEnumAdd(a, 0xa733, 2);           /* Fixed laps */
        gmrEnumAdd(a, 0xa734, 1);           /* Dist lag */
        return 1;
    case TS_LAPS:                           /* "%i" (0xa735) into 0x57d8c0 (gmrEnumAdd copies the text) */
        for (i = 0; i < 5; i++) {
            sprintf(text, (const char *)crsConvertPtr(0xa735), s_fixedLaps[i]);
            gmrEnumAdd(a, (UINT_PTR)text, i);
        }
        return 1;
    case TS_LAG:                            /* "%i m" (0xa736) */
        for (i = 0; i < 3; i++) {
            sprintf(text, (const char *)crsConvertPtr(0xa736), s_lagMetres[i]);
            gmrEnumAdd(a, (UINT_PTR)text, i);
        }
        return 1;
    case TS_TRACK:
        gmrEnumSetup(a, (UINT_PTR)"", NULL, 0.0f, 1);
        for (i = 0; i < 10; i++)
            gmrEnumAdd(a, (UINT_PTR)"", i);
        gmrEnumSelect(a, 0, 0);
        gmrEnumSetSlide(a, 0);
        return 1;
    }
    return 0;
}

/* @ 0x4d9ab0  a text's style */
static int sumStaticStyle(GMPADDR *a)
{
    if (!a)
        return 0;
    switch (a->nmb) {
    case TS_TRACK_NAME:
        gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xd0d0d0, 2);
        gmrStaticSetLine(a, 0x400000, -1);
        break;
    case TS_TRACK_INFO:
        gmrStaticSetStyle(a, g_fontSmash20, 1, 0xd0d0d0, 2);
        break;
    case TS_MODE_NAME:
        gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xd0d0d0, 2);
        gmrStaticSetText(a, 0xa733);
        gmrStaticSetLine(a, 0x400000, 0xd0d0d0);
        break;
    case TS_MODE_INFO:
        gmrStaticSetStyle(a, g_fontSmash20, 1, 0xd0d0d0, 2);
        gmrStaticSetText(a, 0xa738);
        break;
    }
    return 1;
}

/* @ 0x4d98f0  the places from Settings\dlgTWOPLAYERS_RACESUM.ini */
static int sumLayout(GMPGROUP *g)
{
    const LAYOUTKEY *t;
    for (t = s_sumKeys; t->key; t++) {
        GMPADDR *a = gmpGroupFind(g, t->cls, t->id);
        if (!a || !gmrDialogLayout(a, "dlgTWOPLAYERS_RACESUM", t->key))
            return 0;
        if ((a->id == GMR_EDT || a->id == GMR_ENM) && !gmrDialogEnumLayout(a, "dlgTWOPLAYERS_RACESUM", t->key))
            return 0;
    }
    return 1;
}

/* @ 0x4d9200  the page's widgets */
static int sumCreate(GMPGROUP *g)
{
    static const float r0[4] = {0.0f, 0.0f, 0.1f, 0.1f};      /* (0x3dcccccd) */
    const LAYOUTKEY *t;
    char name[0x20];
    float r[4];
    GMPADDR *a;
    int i;
    memcpy(r, r0, sizeof(r));
    for (t = s_sumKeys; t->key; t++) {
        if (t->cls == GMR_ENM) {
            a = member(g, GMR_ENM, t->id, 0x2006, r);
            if (t->text)
                gmrEnumSetup(a, t->text & 0xffff, NULL, 0.5f, 1);
            else
                gmrEnumSetup(a, (UINT_PTR)"", NULL, 0.0f, 1);
            sumEnumItems(a);
            if (t->id == TS_LAG)
                gmpShowAddress(gmpFindAddress(GMR_ENM, TS_LAG), 0);
        } else if (t->cls == GMR_SHS) {
            a = member(g, GMR_SHS, t->id, 6, r);
            gmrShotListSetStrips(a, r, r, 0.0f, 0.0f);
            gmrShotListSetUV(a, s_sumUV);
            gmrShotListSetExtTex(a, 1);
            for (i = 0; i < 10; i++) {
                trackShotName(i, 0, name);
                gmrShotListAdd(a, NULL, name, i);
            }
            gmrShotListSelect(a, 0, 0);
        } else if (t->cls == GMR_STT) {
            a = member(g, GMR_STT, t->id, 6, r);
            sumStaticStyle(a);
        }
    }
    sumLayout(g);
    return 1;
}

/* @ 0x4d93b0 */
static void sumDestroy(GMPGROUP *g)
{
    const LAYOUTKEY *t;
    for (t = s_sumKeys; t->key; t++)
        gmpDestroyAddressPtr(gmpGroupFind(g, t->cls, t->id));
}

/* @ 0x4d96d0  the race mode chosen: its value's choice shown and selectable, the other hidden; the mode's name and
 * explanation */
static void sumModeChanged(GMPGROUP *g)
{
    GMPADDR *a = gmpGroupFind(g, GMR_ENM, TS_MODE);
    int fixed = gmrEnumGetValue(a, gmrEnumGetIndex(a)) == 2;
    setSelectableFlag(gmpGroupFind(g, GMR_ENM, TS_LAG), !fixed);
    setSelectableFlag(gmpGroupFind(g, GMR_ENM, TS_LAPS), fixed);
    gmpShowAddress(gmpFindAddress(GMR_ENM, TS_LAG), !fixed);
    gmpShowAddress(gmpFindAddress(GMR_ENM, TS_LAPS), fixed);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, TS_MODE_INFO), fixed ? 0xa738 : 0xa739);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, TS_MODE_NAME), fixed ? 0xa733 : 0xa734);
}

/* @ 0x4d9810  the track chosen: its shot (sliding unless first), name and description; into the game system */
static void sumTrackChanged(GMPGROUP *g, int first)
{
    char name[0x40], text[0x100];
    GMPADDR *a, *shot;
    int track;
    if (!g || !(a = gmpGroupFind(g, GMR_ENM, TS_TRACK)))
        return;
    track = gmrEnumGetIndex(a);
    if (!(shot = gmpGroupFind(g, GMR_SHS, TS_SHOT)))
        return;
    gmrShotListSelect(shot, track, first == 0);
    trackInfo(track, name, NULL, text, NULL, NULL);
    if (!(a = gmpGroupFind(g, GMR_STT, TS_TRACK_NAME)))
        return;
    gmrStaticSetText(a, (UINT_PTR)name);
    if (!(a = gmpGroupFind(g, GMR_STT, TS_TRACK_INFO)))
        return;
    gmrStaticSetText(a, (UINT_PTR)text);
    gsSetTrack(track);
}

/* the index of the item whose value's entry in `table` is v (count when none) */
static int sumFindValue(GMPADDR *a, const int *table, int v)
{
    int i;
    for (i = 0; i < gmrEnumCount(a); i++)
        if (v == table[gmrEnumGetValue(a, i)])
            break;
    return i;
}

/* @ 0x4d93f0  the choices of the config (TwoPlayers) and the game system. As the original: an unknown lagType leaves
 * the track and the mode's texts as they were made; a fixed-laps value not in the list too */
static int sumShowChoices(GMPGROUP *g)
{
    GMPADDR *a;
    int value, type, i;
    gsGetMode();
    type = gs2GetRaceType(&value);
    gmrEnumSelectValue(gmpGroupFind(g, GMR_ENM, TS_MODE), type, 0);
    if (type == 1) {
        gmpShowAddress(gmpFindAddress(GMR_ENM, TS_LAPS), 0);
        gmpShowAddress(gmpFindAddress(GMR_ENM, TS_LAG), 1);
        a = gmpGroupFind(g, GMR_ENM, TS_LAG);
        i = sumFindValue(a, s_lagMetres, value);
        if (i < gmrEnumCount(a))
            gmrEnumSelect(a, i, 0);
    } else if (type == 2) {
        gmpShowAddress(gmpFindAddress(GMR_ENM, TS_LAG), 0);
        gmpShowAddress(gmpFindAddress(GMR_ENM, TS_LAPS), 1);
        a = gmpGroupFind(g, GMR_ENM, TS_LAPS);
        i = sumFindValue(a, s_fixedLaps, value);
        if (i >= gmrEnumCount(a))
            return 0;
        gmrEnumSelect(a, i, 0);
    } else
        return 0;
    gmrEnumSelect(gmpGroupFind(g, GMR_ENM, TS_TRACK), gsGetTrack(), 0);
    sumModeChanged(g);
    sumTrackChanged(g, 1);
    return 1;
}

/* @ 0x4d95a0  the choices into the game system and the config: Dist lag -> mode 10 and lagMetre, Fixed laps ->
 * mode 9, the laps and fixedNLaps */
static int sumStoreChoices(GMPGROUP *g)
{
    GMPADDR *a = gmpGroupFind(g, GMR_ENM, TS_MODE);
    int type = gmrEnumGetValue(a, gmrEnumGetIndex(a)), laps;
    if (type == 1) {
        gsSetMode(10);
        a = gmpGroupFind(g, GMR_ENM, TS_LAG);
        gs2SetRaceType(1, s_lagMetres[gmrEnumGetValue(a, gmrEnumGetIndex(a))]);
        return 1;
    }
    if (type != 2)
        return 0;
    a = gmpGroupFind(g, GMR_ENM, TS_LAPS);
    laps = s_fixedLaps[gmrEnumGetValue(a, gmrEnumGetIndex(a))];
    gsSetMode(9);
    gsSetLaps(s_fixedLaps[gmrEnumGetValue(a, gmrEnumGetIndex(a))]);
    gs2SetRaceType(2, laps);
    return 1;
}

/* @ 0x4d90e0  the Race summary page */
static int twoSumProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    (void)param;
    switch (msg) {
    case GMP_NOTIFY:                /* 0x4d9680 */
        if (!g)
            return 0;
        if (from && from->nmb == TS_MODE)
            sumModeChanged(g);
        else if (from && from->nmb == TS_TRACK)
            sumTrackChanged(g, 0);
        return 1;
    case GMP_TIMER:                 /* the texts of the focused choice light up */
        gmrDialogLinkColor(g, TS_TRACK, TS_TRACK_NAME);
        gmrDialogLinkColor(g, TS_TRACK, TS_TRACK_INFO);
        gmrDialogLinkColor(g, TS_MODE, TS_MODE_NAME);
        gmrDialogLinkColor(g, TS_MODE, TS_MODE_INFO);
        return 1;
    case GMP_INIT_DIALOG:
        if (!sumCreate(g))
            return 0;
        sumShowChoices(g);
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        sumStoreChoices(g);
        sumDestroy(g);
        return 1;
    case 0x26a:                     /* Next: the choices for the set-up screen and the race */
        sumStoreChoices(g);
        return 1;
    case 0x273:
        sumStoreChoices(g);
        return 1;
    }
    return 1;
}

/* the pages (table 0x56bca4 + 0x10 + id * 4: 0x4d90e0, 0x4c2500, 0x4c2f70) */
static int twoPageProc(int page, int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    if (page == 0x106b)
        return twoSumProc(msg, from, param, g, self);
    if (page == 0x106c)                         /* Options' Input devices (menuoptinput.c) */
        return optInputProc(msg, from, param, g, self);
    if (page == 0x106d)                         /* Options' Customize controls (menuoptctrl.c) */
        return optCtrlProc(msg, from, param, g, self);
    return 1;
}

/* @ 0x4d9000  GMP_NOTIFY: Next, Back, another tab */
static int twoNotify(GMPGROUP *g, int id)
{
    switch (id) {
    case TP_NEXT:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26a, (void *)menuTwoSetupProc);
        return 1;
    case TP_BACK:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
        return 1;
    case 0x106b:
    case 0x106c:
    case 0x106d:
        if (id > 0 && id != s_twoPage && s_twoPage >= TP_FIRST && s_twoPage <= TP_LAST)
            gmrDialogTimer(g, 0.5f, 0x270, NULL, 0x271, (void *)(INT_PTR)id);
        break;
    }
    return 1;
}

/* @ 0x4d8e30 */
int menuTwoPlayersProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static float testWait;
    GMPGROUP *g = (GMPGROUP *)user;
    int value;
    switch (msg) {
    case 0x26a:                     /* after sliding out: the set-up screen */
        if (param)
            gmpPushScreen(gmrDialogProc, param, 6);
        break;
    case GMP_INIT_DIALOG:
        gmrDialogHeader(g, 0x2792, TP_TITLE, 0x2755, TP_NEXT, 0x2713, TP_BACK);
        gmrDialogButton(g, 0, 0x271f, 0x106b, 1, 0, 1);
        gmrDialogButton(g, 1, 0x2731, 0x106c, 1, 0, 1);
        gmrDialogButton(g, 2, 0x2733, 0x106d, 1, 0, 1);
        s_twoPage = TP_FIRST;
        gmrDialogSelectTab(g, 0);
        gs2Load();
        gsSetMode(gs2GetRaceType(&value) == 2 ? 9 : 10);
        break;
    case GMP_TERM_DIALOG:
        gs2Save();
        break;
    case GMP_NOTIFY:
        if (!twoNotify(g, from ? from->nmb : 0))
            return 0;
        break;
    case GMP_TIMER:
        if (splitTest(2, &testWait))
            twoNotify(g, TP_NEXT);
        break;
    case 0x26b:
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    case 0x271:                     /* the page faded out: the next one */
        twoPageProc(s_twoPage, GMP_TERM_DIALOG, NULL, NULL, g, self);
        s_twoPage = (int)(INT_PTR)param;
        twoPageProc(s_twoPage, GMP_INIT_DIALOG, NULL, NULL, g, self);
        gmrDialogSelectTab(g, s_twoPage - TP_FIRST);
        break;
    }
    if (s_twoPage > 0x106a && s_twoPage < 0x106e)
        twoPageProc(s_twoPage, msg, from, param, g, self);
    return 1;
}

/* =========================== the players' set-up screen (0x4bfb90) =========================== */

#define TU_TITLE 0x15e0
#define TU_RACE 0x15e1
#define TU_BACK 0x15e2
#define TU_SKIN1 0x15e3
#define TU_SKIN2 0x15e4
#define TU_CAR1 0x15eb
#define TU_CAR2 0x15ec

static const LAYOUTKEY s_setupKeys[] = {        /* 0x56e618 (player 2's places: player 1's moved down by shift2) */
    {0x15e5, GMR_ENM, "enumBoost0", 0xa988}, {0x15e6, GMR_ENM, "enumBoost0", 0xa988},
    {0x15e7, GMR_ENM, "enumReson0", 0xa989}, {0x15e8, GMR_ENM, "enumReson0", 0xa989},
    {0x15e9, GMR_ENM, "enumTires0", 0xa98a}, {0x15ea, GMR_ENM, "enumTires0", 0xa98a},
    {TU_CAR1, GMR_ENM, "enumCar", 0}, {TU_CAR2, GMR_ENM, "enumCar", 0},
    {TU_SKIN1, GMR_BTN, "none", 0x271c}, {TU_SKIN2, GMR_BTN, "none", 0x271c}, {0, 0, NULL, 0}};
static const int s_partIds[3][2] = {{0x15e5, 0x15e6}, {0x15e7, 0x15e8}, {0x15e9, 0x15ea}};    /* 0x56e6c8 */

static char s_carNames[0x40];       /* 0x149f21c */

/* ---- the two cars' preview block (0x49f290 .. 0x49f660; the garage's block is menugarage.c) ---- */

static const LAYOUTKEY s_splitKeys1[] = {       /* 0x56b620 */
    {0xbbd, GMR_APV, "animCarPreviewSplit", 0}, {0xbbe, GMR_STT, "staticCarNameSplit", 0}, {0, 0, NULL, 0}};
static const LAYOUTKEY s_splitKeys2[] = {       /* 0x56b650 */
    {0xbbf, GMR_APV, "animCarPreviewSplit", 0}, {0xbc0, GMR_STT, "staticCarNameSplit", 0}, {0, 0, NULL, 0}};

static char s_prevName[0x100];      /* 0x1499458 */
static char s_prevClass[0x100];     /* 0x1498658 */
static char s_prevText[0x100];      /* 0x1499558 */
static char s_prevCopy[0x100];      /* 0x1498158 */

/* @ 0x49f660  the places from Settings\dlgCARSCOMM_SPLIT.ini, player 2's moved down by its shift2 */
static int splitPreviewLayout(GMPGROUP *g)
{
    const LAYOUTKEY *t;
    float r[4], shift;
    GMPADDR *a;
    int v;
    for (t = s_splitKeys1; t->key; t++)
        if (!(a = gmpGroupFind(g, t->cls, t->id)) || !gmrDialogLayout(a, "dlgCARSCOMM_SPLIT", t->key))
            return 0;
    if (!setGetInt("dlgCARSCOMM_SPLIT", "shift2", &v))
        return 0;
    shift = (float)((double)(unsigned)v * (double)kf(0x3ada740e));     /* fild qword, fmul 1/600, fstp */
    for (t = s_splitKeys2; t->key; t++) {
        if (!(a = gmpGroupFind(g, t->cls, t->id)) || !gmrDialogLayout(a, "dlgCARSCOMM_SPLIT", t->key))
            return 0;
        gmpGetRect(a, r);
        r[1] = r[1] + shift;
        r[3] = r[3] + shift;
        gmpSetRect(a, r);
    }
    return 1;
}

/* @ 0x49f290  the two turning cars with their "Car" titles */
static void splitPreviewCreate(GMPGROUP *g)
{
    static const float r[4] = {0.0f, 0.0f, 1.0f, 1.0f};
    GMPADDR *a;
    int k;
    for (k = 0; k < 2; k++) {
        member(g, GMR_APV, 0xbbd + 2 * k, 0x1006, r);
        a = member(g, GMR_STT, 0xbbe + 2 * k, 6, r);
        gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 0);
        gmrStaticSetText(a, 0xa21c);
        gmrStaticSetLine(a, 0x400000, -1);
    }
    splitPreviewLayout(g);
}

/* @ 0x49f4d0 */
static void splitPreviewDestroy(GMPGROUP *g)
{
    const LAYOUTKEY *t;
    for (t = s_splitKeys1; t->key; t++)
        gmpDestroyAddressPtr(gmpGroupFind(g, t->cls, t->id));
    for (t = s_splitKeys2; t->key; t++)
        gmpDestroyAddressPtr(gmpGroupFind(g, t->cls, t->id));
}

/* @ 0x4acba0  the menu car of player 0 / 1 (the first or the second set) with the parts {booster, resonator, tires,
 * skin} */
static int splitCarParts(int player, int car, const int *parts)
{
    R3DINST **set = player ? g_menuCar2 : g_menuCar;
    int i;
    if (player < 0 || player >= 2 || car < 0 || car >= 3)
        return 0;
    for (i = 0; i < 4; i++)
        if (parts[i] < 0 || parts[i] >= 4)
            return 0;
    carSetup(1, -1, set[car], set[car], car, (unsigned)parts[1], (unsigned)parts[0], (unsigned)parts[2],
             (unsigned)parts[3]);
    objSetDirty(set[car]->root, 0xffffffffu);
    return 1;
}

/* @ 0x49f3b0  player 0 / 1's car in its preview with the given parts */
static int splitPreviewSet(GMPGROUP *g, int player, int car, const int *parts)
{
    GMPADDR *a;
    int i;
    if (player < 0 || player >= 2 || car < 0 || car >= 3)
        return 0;
    for (i = 0; i < 4; i++)
        if (parts[i] < 0 || parts[i] > 3)
            return 0;
    s_prevText[0] = s_prevClass[0] = s_prevName[0] = 0;
    if (!carInfo(car, s_prevName, s_prevClass, NULL, s_prevText, NULL))
        return 0;
    a = gmpGroupFind(g, GMR_APV, player ? 0xbbf : 0xbbd);
    splitCarParts(player, car, parts);
    gmrApvSet(a, (player ? g_menuCar2 : g_menuCar)[car], (player ? g_menuCam2 : g_menuCam)[car]);
    sprintf(s_prevCopy, "%s", s_prevText);      /* (0x55f1b4 "%s": not shown by this block) */
    return 1;
}

/* @ 0x4c0410  a choice's items */
static int setupEnumItems(GMPADDR *a)
{
    int i;
    if (!a)
        return 0;
    switch (a->nmb) {
    case 0x15e5: case 0x15e6: case 0x15e7: case 0x15e8: case 0x15e9: case 0x15ea:
        gmrEnumAdd(a, 0xa98b, 0);           /* default */
        gmrEnumAdd(a, 0xa98c, 1);           /* level 1 .. 3 */
        gmrEnumAdd(a, 0xa98d, 2);
        gmrEnumAdd(a, 0xa98e, 3);
        return 1;
    case TU_CAR1:
    case TU_CAR2:
        for (i = 0; i < 3; i++) {
            carInfo(i, s_carNames, NULL, NULL, NULL, NULL);
            gmrEnumAdd(a, (UINT_PTR)s_carNames, i);
        }
        return 1;
    }
    return 0;
}

/* @ 0x4c02d0  the places from Settings\dlgTWOPLAYERS_CHOOSE2CARS.ini; player 2's choices moved down by shift2 */
static int setupLayout(GMPGROUP *g)
{
    const LAYOUTKEY *t;
    float r[4];
    double shift;
    GMPADDR *a;
    int v;
    for (t = s_setupKeys; t->key; t++) {
        if (!_stricmp(t->key, "none"))
            continue;
        if (!(a = gmpGroupFind(g, t->cls, t->id)) || !gmrDialogLayout(a, "dlgTWOPLAYERS_CHOOSE2CARS", t->key))
            return 0;
        if (a->id == GMR_ENM && !gmrDialogEnumLayout(a, "dlgTWOPLAYERS_CHOOSE2CARS", t->key))
            return 0;
        if (t->id == TU_CAR2 || t->id == 0x15e6 || t->id == 0x15e8 || t->id == 0x15ea) {
            gmpGetRect(a, r);
            if (!setGetInt("dlgTWOPLAYERS_CHOOSE2CARS", "shift2", &v))
                return 0;
            shift = (double)(unsigned)v * (double)kf(0x3ada740e);         /* fild qword, fmul 1/600 (kept) */
            r[1] = (float)((double)r[1] + shift);
            r[3] = (float)((double)r[3] + shift);
            gmpSetRect(a, r);
        }
    }
    return 1;
}

/* @ 0x4c00d0  both players' cars and parts shown (the previews and the choices) */
static int setupShow(GMPGROUP *g)
{
    int parts[2][4], car, p, k;
    GMPADDR *a;
    for (p = 0; p < 2; p++) {
        car = gs2GetCar(p);
        if (car < 0 || car > 2)
            return 0;
        for (k = 0; k < 4; k++) {
            parts[p][k] = gs2GetPart(p, k);
            if (parts[p][k] < 0 || parts[p][k] > 3)
                return 0;
        }
        splitPreviewSet(g, p, car, parts[p]);
        if (!(a = gmpGroupFind(g, GMR_ENM, p ? TU_CAR2 : TU_CAR1)))
            return 0;
        gmrEnumSelectValue(a, car, 0);
        for (k = 0; k < 3; k++) {
            if (!(a = gmpGroupFind(g, GMR_ENM, s_partIds[k][p])))
                return 0;
            gmrEnumSelectValue(a, parts[p][k], 0);
        }
    }
    return 1;
}

/* @ 0x4c01e0  the choices into the two players' values */
static int setupStore(GMPGROUP *g)
{
    GMPADDR *a;
    int p, k;
    for (p = 0; p < 2; p++) {
        if (!(a = gmpGroupFind(g, GMR_ENM, p ? TU_CAR2 : TU_CAR1)))
            return 0;
        gs2SetCar(p, gmrEnumGetValue(a, gmrEnumGetIndex(a)));
        for (k = 0; k < 3; k++) {
            if (!(a = gmpGroupFind(g, GMR_ENM, s_partIds[k][p])))
                return 0;
            gs2SetPart(p, k, gmrEnumGetValue(a, gmrEnumGetIndex(a)));
        }
    }
    return 1;
}

/* @ 0x4bff20  the screen's widgets: the previews (the second car set takes the first one's matrices), Next skin
 * of player 1 (slot 0) and player 2 (slot 5), the choices */
static int setupCreate(GMPGROUP *g)
{
    static const float r[4] = {0.0f, 0.0f, 0.1f, 0.1f};       /* (0x3dcccccd) */
    const LAYOUTKEY *t;
    GMPADDR *a;
    int i;
    gs2GetCar(0);
    gs2GetCar(1);
    splitPreviewCreate(g);
    for (i = 0; i < 3; i++)
        if (g_menuCar[i] && g_menuCar2[i])
            memcpy(g_menuCar2[i]->matrix, g_menuCar[i]->matrix, sizeof(g_menuCar2[i]->matrix));
    for (t = s_setupKeys; t->key; t++) {
        if (t->cls == GMR_BTN) {
            if (t->id == TU_SKIN1)
                gmrDialogButton(g, 0, (UINT_PTR)(t->text & 0xffff), t->id, 1, 1, 0);
            else if (t->id == TU_SKIN2)
                gmrDialogButton(g, 5, (UINT_PTR)(t->text & 0xffff), t->id, 1, 1, 0);
            gmpSendMsg(gmpGroupFind(g, GMR_BTN, t->id), 0x267, NULL, NULL);
        } else if (t->cls == GMR_ENM) {
            a = member(g, GMR_ENM, t->id, 0x2006, r);
            if (t->text)
                gmrEnumSetup(a, t->text & 0xffff, NULL, 0.5f, 0);
            else
                gmrEnumSetup(a, (UINT_PTR)"", NULL, 0.0f, 0);
            setupEnumItems(a);
        }
    }
    setupLayout(g);
    setupShow(g);
    return 1;
}

/* @ 0x4c0090 */
static void setupDestroy(GMPGROUP *g)
{
    const LAYOUTKEY *t;
    for (t = s_setupKeys; t->key; t++)
        gmpDestroyAddressPtr(gmpGroupFind(g, t->cls, t->id));
    splitPreviewDestroy(g);
}

/* @ 0x4bfce0  GMP_NOTIFY: Race / Back (slide out, then 0x26d / 0x26b), Next skin, a choice */
static int setupNotify(GMPGROUP *g, GMPADDR *from)
{
    int id = from ? from->nmb : 0, p, k;
    switch (id) {
    case TU_RACE:
    case TU_BACK:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, id == TU_RACE ? 0x26d : 0x26b, NULL);
        setupShow(g);
        return 1;
    case TU_SKIN1:
    case TU_SKIN2:
        p = id == TU_SKIN2;
        gs2SetPart(p, 3, (gs2GetPart(p, 3) + 1) % 4);
        break;
    case 0x15e5: case 0x15e6: case 0x15e7: case 0x15e8: case 0x15e9: case 0x15ea:
        p = (id - 0x15e5) & 1;
        k = (id - 0x15e5) >> 1;
        gs2SetPart(p, k, gmrEnumGetValue(from, gmrEnumGetIndex(from)));
        break;
    case TU_CAR1:
    case TU_CAR2:
        gs2SetCar(id == TU_CAR2, gmrEnumGetValue(from, gmrEnumGetIndex(from)));
        break;
    default:
        return 1;
    }
    setupShow(g);
    return 1;
}

/* 0x26d: the race: the track's level with the split screen's entry "2PLEntry" (the mode and laps come from the
 * Race summary page) */
static void setupStartRace(GMPADDR *from)
{
    char level[0x20];
    const char *force = getenv("RCCARSRE_TRACK");
    gmrPlaySound(5, from ? from->nmb : 0);
    if (force && force[0] >= '0' && force[0] <= '9' && !force[1]) {    /* (rebuild-only test aid, menuquick.c) */
        gsSetTrack(force[0] - '0');
        logMsg("Two players: RCCARSRE_TRACK: track %i", gsGetTrack());
    }
    trackInfo(gsGetTrack(), NULL, level, NULL, NULL, NULL);
    gmpCloseScreens(0);
    if ((force = getenv("RCCARSRE_SPLITMODE")) != NULL && (atoi(force) == 9 || atoi(force) == 10)) {
        gsSetMode(atoi(force));     /* (rebuild-only test aid: 9 fixed laps, 10 distance lag; after the screens'
                                     * TERM, which stores the page's choice) */
        logMsg("Two players: RCCARSRE_SPLITMODE: mode %i", gsGetMode());
    }
    gmsiSetMode(2);
    musicStop();
    logLevel(2, "Two players: mode %i, %i laps, track %i (%s), cars %i / %i\n", gsGetMode(), gsGetLaps(),
             gsGetTrack(), level, gs2GetCar(0), gs2GetCar(1));
    gmLoadMap(level, "2PLEntry");
}

/* @ 0x4bfb90 */
int menuTwoSetupProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static float testWait;
    GMPGROUP *g = (GMPGROUP *)user;
    (void)param;
    (void)self;
    switch (msg) {
    case GMP_NOTIFY:
        if (!setupNotify(g, from))
            return 0;
        break;
    case GMP_INIT_DIALOG:
        gmrDialogHeader(g, 0x2792, TU_TITLE, 0x2717, TU_RACE, 0x2713, TU_BACK);
        if (!setupCreate(g))
            return 0;
        setupShow(g);
        return 1;
    case GMP_TERM_DIALOG:
        setupStore(g);
        setupDestroy(g);
        return 1;
    case GMP_SCREEN_TOP:
        splitPreviewLayout(g);
        return 1;
    case GMP_RENDER_ITEM:               /* (modern SplitInput: which device drives which player, near the bottom) */
        if (g_fontSmash20 && fontReady(g_fontSmash20)) {
            char line[160];
            float r[4];
            inpSplitDescribe(line, sizeof(line));
            r[0] = 0.0f, r[1] = (float)g_screenH * 0.86f, r[2] = (float)g_screenW, r[3] = (float)g_screenH * 0.91f;
            fontDrawTextF(g_fontSmash20, line, r, FONT_PROP | FONT_HCENTER | FONT_VCENTER, 0xffffff60u);
        }
        return 1;
    case GMP_TIMER:
        if (splitTest(3, &testWait))
            gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26d, NULL);
        break;
    case 0x26b:
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    case 0x26d:
        setupStartRace(from);
        break;
    }
    return 1;
}
