/* The championship's pre-race screen: the handler 0x4c04d0 on the race screens' dialog procedure 0x4de690, pushed
 * by the Championship screen's Race (0x4be260's 0x26d -1: 0x43fa50(0x4de690, 0x4c04d0, 4, -1); flags 4 = GMPS_IDLE)
 * over the Championship screen. Read from the disassembly of 0x4c04d0, 0x4c0720 (create), 0x4c0b70 (destroy),
 * 0x4c0c20 (the buttons), 0x4c0c90 (the table's rows), 0x4c1040 (the face cell) and 0x4c1180 (Settings\dlgCHRACE).
 *
 * The page: the screen dimmed (0x471490 0x7f000020) and the panel 0x56e758 in the `messagebox` frame (0x4acc30
 * kind 0) in the page's colour, then the widgets (0x265); 0x4de690 then dims once more and draws them again, as for
 * the results page (raceresults.c). Its widgets:
 *  - the table 0xce6 (`&TBL`, not selectable): six columns - the face, "Player" (0xa1bd), "Car" (0xa1be), "Engine"
 *    (0xa1bf), "Booster" (0xa1c0), "Tires" (0xa1c1); the header in Smash26; a rule under the header and one under
 *    the table (0x500000), an arrow mark at every row (flags2 1). The rows: the player (face 0, the name in Smash26,
 *    the car's class name, the levels of the car's resonator / booster / tires: PLAYERCAR value[1] / [0] / [2]), then
 *    every AI racer 1 .. 5 the track's championship races have (0x4a9880(track, n, 5): AI<n>Races bit 4) with its
 *    face (0x4e5c70 into *AIPlayer<n>), name, car class and AI<n>Reson / Boost / Tires; a level is "level %i"
 *    (0xa1c2), 0 or less "none" (0xa1c3). A row's face cell has no text: the table asks the page (0x275), which
 *    draws the face texture (the row's data) at most 0.5948276 of the cell's height wide (0x4c1040);
 *  - the statics 0xce7 'Track: "<name>"' (0xa1ba), 0xce8 "You are to pay: <fee>" (0xa1b8, RaceTariff), 0xce9 "Prize:
 *    <Place1>" (0xa1bb), 0xcea "(remainder will be: <cash - fee>)" (0xa1b9, Smash20); money by `Currency`
 *    (0x4a9a00);
 *  - the buttons 0xce4 "Race" (0x2717, the message box button look 1) and 0xce5 "Back" (0x2713, look 0).
 * The places from Settings\dlgCHRACE (0x4c1180): rectFrame (the panel, 800 x 600 units), the widgets of the table
 * 0x56e768 (staticMapInfo, table, buttonRace, buttonBack, staticPayment, staticPrize, staticRemainder), the table's
 * header / row heights, tableColWidht0 .. 4 [sic] (the sixth column the rest), tableMordaShift.
 * Race / Back fade the page out (0.5 s, 0x4deb70), then 0x26b with the button: Back pops the page (back to the
 * Championship screen), Race takes the fee (RaceTariff) off the cash, saves the profile (plrSave = 0x4e7fe0: only
 * <exe dir>\Saves\Players) and loads the track's level with "ChampionshipEntry" on track 9 (beach_4), else
 * "RaceEntry". Esc pops the page at once (0x8c with the menu map's action 0xc).
 *
 * Interim: the player's face is put into *DefaultPlayer here (facesLoadSys + faceSetPlayer, as racers.c's interim
 * place; the original fills it whenever the current player changes, 0x4e85b0, after the system faces are loaded at
 * a game event); an AI without a face picture keeps its row without a face (racersAiInfo). */
#include <stdio.h>
#include <string.h>
#include "net.h"
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "gamefont.h"
#include "gameinfo.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "gmr.h"
#include "gminput.h"
#include "players.h"
#include "race.h"
#include "racers.h"
#include "racelogic.h"
#include "settings.h"
#include "gmload.h"
#include "music.h"
#include "faces.h"

#define CR_RACE 0xce4
#define CR_BACK 0xce5
#define CR_TABLE 0xce6
#define CR_TRACK 0xce7
#define CR_PAY 0xce8
#define CR_PRIZE 0xce9
#define CR_REST 0xcea

static const float s_full[4] = {0.0f, 0.0f, 1.0f, 1.0f};               /* 0x564830 */
static const float s_tableRect[4] = {0.05f, 0.2f, 0.7125f, 0.85f};      /* 0x56e740 */
static float s_itemHeight = 0.15f;      /* 0x56e750 (0x3e19999a, then dlgCHRACE tableItemHeight) */
static float s_panel[4] = {0.1f, 0.1f, 0.9f, 0.9f};                    /* 0x56e758 */
static float s_mordaShift;              /* 0x149f4dc dlgCHRACE tableMordaShift */
static char s_text[0x20];               /* 0x149f43c */
static char s_car[0x100];               /* 0x149f2bc */

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

/* a level cell: "level %i" (0xa1c2) or "none" (0xa1c3) */
static void levelCell(GMPADDR *t, int row, int col, int v)
{
    if (v > 0)
        gmrTableSetCell(t, row, col, g_fontSmash20, 0x110001, 0xffffffffu, 0, 0xa1c2, v);
    else
        gmrTableSetCell(t, row, col, g_fontSmash20, 0x110001, 0xffffffffu, 0, (UINT_PTR)"%s", crsConvertPtr(0xa1c3));
}

/* @ 0x4c0c90  the rows: the player, then the track's championship opponents (AI 1 .. 5 with bit 4) */
static int fillTable(GMPGROUP *g)
{
    GMPADDR *t;
    PLAYER *p;
    RACERAI ai;
    int car, n, row;
    if (!g || !(t = gmpGroupFind(g, GMR_TBL, CR_TABLE)))
        return 0;
    gmrTableClear(t);
    p = plrGetCurrent();
    if (!p)                                     /* (the original reads the profile without a check) */
        return 0;
    facesLoadSys();                             /* Interim (see the file header) */
    faceSetPlayer(p->face ? p->face : faceDefault());
    gmrTableAddRow(t, s_itemHeight, faceTexture(0));
    gmrTableSetCell(t, 0, 1, g_fontSmash26, 0x100001, 0xffffffffu, 0x400000, (UINT_PTR)"%s", playerDisplayName(0, p->name));  /* (modern PlayerName) */
    car = gsGetCar();
    s_car[0] = 0;
    carInfo(car, NULL, s_car, NULL, NULL, NULL);
    gmrTableSetCell(t, 0, 2, g_fontSmash20, 0x110001, 0xffffffffu, 0, (UINT_PTR)"%s", s_car);
    if (car >= 0 && car < 3) {                  /* (the original indexes without a check) */
        levelCell(t, 0, 3, p->cars[car].value[1]);      /* +0x130 the resonator */
        levelCell(t, 0, 5, p->cars[car].value[2]);      /* +0x134 the tires */
        levelCell(t, 0, 4, p->cars[car].value[0]);      /* +0x12c the booster */
    }
    for (n = 1; n < 6; n++) {
        if (!racersAiInRace(gsGetTrack(), n, 5) || !racersAiInfo(gsGetTrack(), n, &ai))
            continue;
        faceSetAI(n, ai.face);                  /* 0x4e5c70(n, record + 0x40) */
        gmrTableAddRow(t, s_itemHeight, faceTexture(n));
        row = gmrTableRowCount(t) - 1;
        gmrTableSetCell(t, row, 1, g_fontSmash20, 0x100001, 0xffffffffu, 0x400000, (UINT_PTR)"%s", ai.name);
        s_car[0] = 0;
        carInfo(ai.car, NULL, s_car, NULL, NULL, NULL);
        gmrTableSetCell(t, row, 2, g_fontSmash20, 0x110001, 0xffffffffu, 0, (UINT_PTR)"%s", s_car);
        levelCell(t, row, 3, ai.reson);         /* record + 0x24 */
        levelCell(t, row, 5, ai.tires);         /* + 0x1c */
        levelCell(t, row, 4, ai.booster);       /* + 0x20 */
    }
    return 1;
}

/* @ 0x4c1180  the places from Settings\dlgCHRACE; 0 when a value is missing (the rest stays as it was) */
static int layout(GMPGROUP *g)
{
    static const struct {
        int id;
        unsigned cls;
        const char *name;
    } map[7] = {{CR_TRACK, GMR_STT, "staticMapInfo"}, {CR_TABLE, GMR_TBL, "table"}, {CR_RACE, GMR_MBB, "buttonRace"},
                {CR_BACK, GMR_MBB, "buttonBack"}, {CR_PAY, GMR_STT, "staticPayment"},
                {CR_PRIZE, GMR_STT, "staticPrize"}, {CR_REST, GMR_STT, "staticRemainder"}};     /* 0x56e768 */
    GMPADDR *a, *t;
    char key[0x80];                             /* 0x149f45c */
    float r[4], head, w[6];
    int v, i;
    if (!setGetInt("dlgCHRACE", "rectFrameX0", &v))
        return 0;
    r[0] = (float)((double)(unsigned)v * kf(0x3aa3d70a));       /* fild qword (unsigned) * 0.00125 */
    if (!setGetInt("dlgCHRACE", "rectFrameY0", &v))
        return 0;
    r[1] = (float)((double)(unsigned)v * kf(0x3ada740e));       /* * 1/600 */
    if (!setGetInt("dlgCHRACE", "rectFrameSX", &v))
        return 0;
    r[2] = (float)((double)(unsigned)v * kf(0x3aa3d70a) + r[0]);
    if (!setGetInt("dlgCHRACE", "rectFrameSY", &v))
        return 0;
    r[3] = (float)((double)(unsigned)v * kf(0x3ada740e) + r[1]);
    memcpy(s_panel, r, sizeof(r));
    for (i = 0; i < 7; i++)
        if (!(a = gmpGroupFind(g, map[i].cls, map[i].id)) || !gmrDialogLayout(a, "dlgCHRACE", map[i].name))
            return 0;
    if (!(t = gmpGroupFind(g, GMR_TBL, CR_TABLE)) || !setGetFloat("dlgCHRACE", "tableHeadHeight", &head))
        return 0;
    gmrTableSetHeadHeight(t, head);
    if (!setGetFloat("dlgCHRACE", "tableItemHeight", &s_itemHeight))
        return 0;
    gmrTableSetRowHeights(t, s_itemHeight);
    w[5] = 1.0f;
    for (i = 0; i < 5; i++) {
        sprintf(key, "tableColWidht%i", i);     /* (sic, 0x56e878) */
        if (!setGetFloat("dlgCHRACE", key, &w[i]))
            return 0;
        w[5] = w[5] - w[i];
    }
    if (!(0.0f <= w[5] && w[5] < 1.0f))
        return 0;
    gmrTableSetWidths(t, w);
    return setGetFloat("dlgCHRACE", "tableMordaShift", &s_mordaShift);
}

/* @ 0x4c0720  the widgets (see the file header), then the layout; 0x5098d0(g) at the end only returns 1 */
static int create(GMPGROUP *g)
{
    static const unsigned widths[6] = {0x3dcccccd, 0x3e428f5c, 0x3e2e147b, 0x3e3851ec, 0x3e3851ec, 0x3e3851ec};
    static const UINT_PTR head[6] = {0xa1bd, 0, 0xa1be, 0xa1bf, 0xa1c0, 0xa1c1};    /* 1: "" (0x584e4c) */
    PLAYER *p;
    GMPADDR *t, *a;
    char name[0x20];
    float w[6], r[4];
    int track = gsGetTrack(), access = 0, tariff = 0, prizes[3] = {0, 0, 0}, i;
    p = plrGetCurrent();
    t = gmpGroupCreateMember(g, GMR_TBL, CR_TABLE, 6);
    gmpSetRect(t, s_tableRect);
    for (i = 0; i < 6; i++)
        w[i] = kf(widths[i]);
    gmrTableSetup(t, NULL, 6, w, 0x500000, 1);
    gmrTableSetHeader(t, kf(0x3dcccccd), 0);
    for (i = 0; i < 6; i++)                     /* 0x4bc7d0: the first left, the others centred */
        gmrTableSetHeadCell(t, i, g_fontSmash26, i == 0 ? 0x100001 : 0x110001, 0xffffffffu, i == 0,
                            head[i] ? head[i] : (UINT_PTR)"");
    fillTable(g);
    r[0] = s_tableRect[0];                      /* the statics above the table */
    r[1] = s_tableRect[1] - kf(0x3d19999a);     /* 0x56e754 */
    r[2] = s_tableRect[2];
    r[3] = s_tableRect[1];
    a = gmpGroupCreateMember(g, GMR_STT, CR_PAY, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x210001, 0xffffffffu, 0);
    trackCosts(track, &access, &tariff, prizes);
    moneyText((float)tariff, s_text, sizeof(s_text));
    gmrStaticSetText(a, (UINT_PTR)"%s: %s", crsConvertPtr(0xa1b8), s_text);
    a = gmpGroupCreateMember(g, GMR_STT, CR_PRIZE, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x210001, 0xffffffffu, 0);
    moneyText((float)prizes[0], s_text, sizeof(s_text));
    gmrStaticSetText(a, (UINT_PTR)"%s: %s", crsConvertPtr(0xa1bb), s_text);
    a = gmpGroupCreateMember(g, GMR_STT, CR_REST, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash20, 0x210001, 0xffffffffu, 0);
    moneyText((float)((p ? p->points : 0) - tariff), s_text, sizeof(s_text));  /* the cash (+0x11c) less the fee */
    gmrStaticSetText(a, (UINT_PTR)"(%s: %s)", crsConvertPtr(0xa1b9), s_text);
    r[0] = s_tableRect[0];
    r[1] = s_tableRect[1] - kf(0x3dcccccd);     /* 0x554424 */
    r[2] = s_tableRect[2];
    r[3] = s_tableRect[1];
    a = gmpGroupCreateMember(g, GMR_STT, CR_TRACK, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x110001, 0xffffffffu, 0);
    name[0] = 0;
    trackInfo(track, name, NULL, NULL, NULL, NULL);
    lstrcpynA(s_text, name, sizeof(s_text));
    gmrStaticSetText(a, (UINT_PTR)"%s: \"%s\"", crsConvertPtr(0xa1ba), s_text);
    r[0] = 1.0f - r[2];                         /* the buttons */
    r[1] = kf(0x3f666666);
    r[2] = r[0] + kf(0x3e2ccccd);
    r[3] = kf(0x3f75c28f);
    a = gmpGroupCreateMember(g, GMR_MBB, CR_RACE, 0x2006);
    gmpSetRect(a, r);
    gmrMsgButtonSet(a, 0x2717, 1);
    r[0] = kf(0x3ea3d70a);
    r[2] = kf(0x3efa3d70);
    a = gmpGroupCreateMember(g, GMR_MBB, CR_BACK, 0x2006);
    gmpSetRect(a, r);
    gmrMsgButtonSet(a, 0x2713, 0);
    if (!layout(g))
        logLevel(2, "Championship: pre-race: Settings dlgCHRACE incomplete, the defaults stay\n");     /* (rebuild) */
    return 1;
}

/* @ 0x4c0b70 */
static void destroy(GMPGROUP *g)
{
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_TBL, CR_TABLE));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, CR_PAY));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, CR_PRIZE));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, CR_REST));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, CR_TRACK));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_MBB, CR_RACE));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_MBB, CR_BACK));
}

/* @ 0x4c1040  (0x275 from the table: a cell without text) the face texture (the row's data) in the first column:
 * the cell less tableMordaShift on the right, at most 0.5948276 of its height wide and 1.6811594 of that high,
 * centred; the picture's top 0.6171875, in the table's alpha */
static int faceCell(GMPADDR *from, GMRTBLDRAW *d)
{
    static const float uv[4] = {0.0f, 0.0f, 1.0f, 0.6171875f};
    float x1, w, h, k, cy, r[4];
    unsigned alpha;
    if (!from || from->id != GMR_TBL || !d)
        return 0;
    if (d->col != 0 || d->row < 0)
        return 1;
    if (!d->data)
        return 0;
    alpha = gmpGetColor(from) >> 24;
    x1 = d->rect[2] - s_mordaShift;
    w = x1 - d->rect[0];
    h = d->rect[3] - d->rect[1];
    k = h * kf(0x3f18469f);
    if (!(w < k))
        w = k;
    k = w * kf(0x3fd7303b);
    if (!(h < k))
        h = k;
    r[2] = (x1 + d->rect[0] + w) * 0.5f;
    cy = (h + d->rect[3] + d->rect[1]) * 0.5f;
    r[3] = cy;
    r[0] = r[2] - w;
    r[1] = cy - h;
    r2dSprite(r, (TEXTURE *)d->data, alpha << 24 | 0xffffffu, 4, uv);
    return 1;
}

/* @ 0x4c0646  Race: the fee off the cash, the profile saved, the level with its entry script */
static void startRace(void)
{
    PLAYER *p = plrGetCurrent();
    char level[0x20];
    int track = gsGetTrack(), tariff = 0;
    trackCosts(track, NULL, &tariff, NULL);
    if (p) {                                    /* (the original: no check) */
        p->points -= tariff;
        plrSave(p);
    }
    level[0] = 0;
    trackInfo(track, NULL, level, NULL, NULL, NULL);
    gmpCloseScreens(0);
    gmsiSetMode(2);                             /* 0x4e5070(2) */
    musicStop();
    logLevel(2, "Championship: race on track %i (%s), fee %i, entry %s\n", track, level, tariff,
             track == 9 ? "ChampionshipEntry" : "RaceEntry");
    gmLoadMap(level, track == 9 ? "ChampionshipEntry" : "RaceEntry");
}

/* @ 0x4c04d0  the handler on 0x4de690 (gmrRaceDialogProc): 0 stops a message there */
static int handler(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    switch (msg) {
    case GMP_INIT_DIALOG:
        if (!create(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        gmpSetColor(self, 0xffffffffu);
        gmpAnimColor(self, 3, 0, 0xff, 0.5f, 0, 1);
        return 1;
    case GMP_TERM_DIALOG:
        destroy(g);
        return 1;
    case GMP_RENDER:
        r2dRect(s_full, 0x7f000020u, 4);
        gmrPanelFrame(s_panel, 0, gmpGetColor(self), 4);
        gmpGroupBroadcast(g, 0x265, NULL, 0, g->addr);
        return 1;
    case GMP_NOTIFY:                            /* @ 0x4c0c20  Race / Back: fade out, then 0x26b with the id */
        if (from && (from->nmb == CR_RACE || from->nmb == CR_BACK))
            gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, (void *)(INT_PTR)from->nmb);
        return 1;
    case 0x8c:                                  /* Esc: the page goes at once */
        if (inpFired((const INPUTMAP *)param, INP_ESC)) {
            gmpPopScreen(g, 1, 1, 1);
            return 0;
        }
        return 1;
    case 0x26b:
        if ((INT_PTR)param == CR_BACK) {
            gmpPopScreen(g, 1, 1, 1);
            return 0;
        }
        if ((INT_PTR)param == CR_RACE) {
            startRace();
            return 0;
        }
        return 1;
    case 0x275:
        faceCell(from, (GMRTBLDRAW *)param);
        return 1;
    }
    return 1;
}

/* 0x4be260's 0x26d -1: 0x43fa50(0x4de690, 0x4c04d0, 4, -1) */
int menuChampRaceShow(void)
{
    GMPGROUP *g = gmpPushScreen(gmrRaceDialogProc, (void *)handler, GMPS_IDLE);
    logLevel(5, "Championship: pre-race screen %s\n", g ? "pushed" : "failed");
    return g != NULL;
}
