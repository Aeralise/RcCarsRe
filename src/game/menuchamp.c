/* The Championship screen (handler 0x4be260 under the dialog procedure 0x4de310, opened by the main menu's
 * Championship button 0x643 and after a championship / training race by 0x4e0930): the header "Championship"
 * (0x2743, id 0x76c) with Race (0x76d) and Back (0x76e), the tabs Championship (0x76f: the track table page
 * 0x4be740), Map and info (0x770, 0x4cab20) and Track stats (0x771, 0x4d8160) - page table 0x56e398 = 0x56c5dc +
 * id * 4 - and the buttons Garage (0x772, its screen 0x4c6000), New championship (0x773, slot 4, made by the track
 * page) and Training (0x774, slot 6). The current page (0x149eea0) gets every message of the screen; the screen
 * runs with the race mode 5 and the -dev flag 0x100 of 0x149a710 (cleared when it goes).
 * The track page: the table 0x775 (Track, Scores req. = AccessCash, Cost = RaceTariff, Place = the profile's last
 * place on the track, Prize = Place1 / 2 / 3 of championship.ini), the track's name (0x777) and its three lines
 * (0x778: the scores and the fee, the prizes, the last result or why the track is closed), the player's card;
 * places from Settings\dlgCHAMP.
 * Race (0x76d, or a double click on the table): the track must be open (else 0x9fe0 / 0x9fe1) and the player's cash
 * must cover the fee (0x9fd7), mode 5 must verify (0x2a83); then 0x26d -1 pushes the pre-race screen 0x4c04d0 on
 * the race dialog procedure 0x4de690 (src\game\menuchrace.c: the opponents, the fee, Race / Back). Training (0x774): mode 4 (3 laps), no fee, 0x26d -2 starts the track's
 * "RaceEntry" at once. New championship (0x773): after "Warning! ..." (0x9fdf) the profile starts again (0x4e8490:
 * DefaultCash, score 0, the cars of IsEnabled; the tracks' places stay), saved at once.
 *
 * Saves: the profile is written only by plrSave (0x4e7fe0), into <exe dir>\Saves\Players (saves.c).
 * The Map and info / Track stats pages are src\game\menumapinfo.c / menutrackstat.c (shared with the Quick race);
 * the table's scroll bar `&VSB` 0x776 is src\game\gmrvsb.c. */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gamefont.h"
#include "gameinfo.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "gmr.h"
#include "gminput.h"
#include "players.h"
#include "race.h"
#include "settings.h"
#include "gmload.h"
#include "music.h"
#include "luamod.h"

#define CH_FIRST 0x76f                  /* the page tabs 0x76f .. 0x771 */
#define CH_LAST 0x771
#define CH_TABLE 0x775
#define CH_VSB 0x776
#define CH_NAME 0x777
#define CH_INFO 0x778
#define CH_NEW 0x773
#define CH_TRAIN 0x774
#define CH_MOD 0x77f

static int s_page;                      /* 0x149eea0 */
static float s_itemHeight = 0.13511133f;        /* 0x56e3b8 (0x3e0a5ca6, then dlgCHAMP tableMainItemHeight) */
static char s_money[5][0x40];           /* 0x149ebe0 .. 0x149ed20 */
static char s_line[3][0x80];            /* 0x149efa4 / 0x149f024 / 0x149f0a4 */

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

static GMPADDR *table(GMPGROUP *g)
{
    return gmpGroupFind(g, GMR_TBL, CH_TABLE);
}

/* @ 0x4bf260  a place's text: 1st .. 6th */
static const char *placeText(int place)
{
    static const UINT_PTR ids[6] = {0x9fd0, 0x9fd1, 0x9fd2, 0x9fda, 0x9fdb, 0x9fdc};
    return place >= 0 && place < 6 ? crsConvertPtr(ids[place]) : NULL;
}

/* the Place column's text (0x4bf300 / 0x4bf0d0): "---" closed, "n/a" never raced or no place, else the place */
static const char *placeCell(PLAYER *p, int track)
{
    const PLAYERTRACK *t = &p->tracks[track];
    if (!plrTrackOpen(p, track))
        return crsConvertPtr(0x9fc9);
    if (!t->races_ || t->place < 0 || t->place > 5)
        return crsConvertPtr(0x9fca);
    return placeText(t->place);
}

/* @ 0x4bf300  the table's rows (the tracks with their prices, the player's places), the scroll bar; the selection
 * kept (the first time: the chosen track's row, scrolled to the middle); the chosen track follows the selection.
 * The track's name is a cell format in the original (0x4bc6d0(.., name)); "%s" here. */
static int fillTable(GMPGROUP *g)
{
    GMPADDR *t;
    PLAYER *p;
    void *sel = NULL;
    char name[0x80], money[0x40];
    int i, access, tariff, prizes[3], row;
    if (!g || !(t = table(g)) || !(p = plrGetCurrent()))
        return 0;
    if (gmrTableRowCount(t) > 0)
        sel = gmrTableGetSelectedData(t);
    gmrTableClear(t);
    for (i = 0; i < 10; i++) {
        trackInfo(i, name, NULL, NULL, NULL, NULL);
        access = tariff = prizes[0] = prizes[1] = prizes[2] = 0;    /* (the original: the stack's last values) */
        trackCosts(i, &access, &tariff, prizes);
        gmrTableAddRow(t, s_itemHeight, &p->tracks[i]);
        gmrTableSetCell(t, i, 0, g_fontSmash20, 0x100001, 0xffffffffu, 0x400000, (UINT_PTR)"%s", name);
        gmrTableSetCell(t, i, 3, g_fontSmash20, 0x110001, 0xffffffffu, 0, (UINT_PTR)placeCell(p, i));
        gmrTableSetCell(t, i, 1, g_fontSmash20, 0x110001, 0xffffffffu, 0, (UINT_PTR)"%i", access);
        moneyText((float)tariff, money, sizeof(money));
        gmrTableSetCell(t, i, 2, g_fontSmash20, 0x110001, 0xffffffffu, 0, (UINT_PTR)"%s", money);
        gmrTableSetCell(t, i, 4, g_fontSmash20, 0x110001, 0xffffffffu, 0, (UINT_PTR)"%i/%i/%i", prizes[0], prizes[1],
                        prizes[2]);
    }
    gmrTableAddScrollBar(t, CH_VSB, kf(0x3d23d70a));
    if (!sel) {
        i = gsGetTrack();
        if (i >= 0 && i < 10 && (row = gmrTableFindData(t, &p->tracks[i])) >= 0) {
            gmrTableSelect(t, row);
            gmrTableSetFirst(t, row - gmrTableVisibleRows(t) / 2 + 1);
        }
        return 1;
    }
    if ((row = gmrTableFindData(t, sel)) >= 0) {
        gmrTableSelect(t, row);
        gmrTableSetFirst(t, row - gmrTableVisibleRows(t) / 2 + 1);
    }
    if (gmrTableGetSelected(t) >= 0)
        gsSetTrack(gmrTableGetSelected(t));
    return 1;
}

/* @ 0x4bf0d0  the Place column again; the chosen track's row scrolled to the middle */
static int refreshPlaces(GMPGROUP *g)
{
    GMPADDR *t;
    PLAYER *p;
    int track = gsGetTrack(), i, row;
    if (!g || !(t = table(g)) || !(p = plrGetCurrent()))
        return 0;
    for (i = 0; i < 10; i++)
        gmrTableSetCell(t, i, 3, g_fontSmash20, 0x110001, 0xffffffffu, 0, (UINT_PTR)placeCell(p, i));
    if (track < 0 || track >= 10)
        return 0;
    if ((row = gmrTableFindData(t, &p->tracks[track])) >= 0)
        gmrTableSetFirst(t, row - gmrTableVisibleRows(t) / 2 + 1);
    return 1;
}

/* @ 0x4bee60  the chosen track: its row selected, Training selectable when the track is open, 0x279, the card,
 * the name and the three lines */
static void showTrack(GMPGROUP *g)
{
    GMPADDR *t, *a;
    PLAYER *p;
    char name[0x40];
    int track, access = 0, tariff = 0, prizes[3] = {0, 0, 0}, done, i;
    float v[5];
    if (!g)
        return;
    track = gsGetTrack();
    p = plrGetCurrent();
    if (track < 0 || track >= 10)
        return;
    t = table(g);
    gmrTableSelect(t, track);
    if (!gmrTableGetData(t, track))
        return;
    gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, CH_TRAIN), plrTrackOpen(NULL, track));
    gmpGroupBroadcast(g, 0x279, NULL, 0, NULL);
    gmrPlayerCardSet(g, plrGetCurrent(), 0);
    trackCosts(track, &access, &tariff, prizes);
    trackInfo(track, name, NULL, NULL, NULL, NULL);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, CH_NAME), (UINT_PTR)"%s", name);    /* (0x4bb8c0(.., name)) */
    a = gmpGroupFind(g, GMR_STT, CH_INFO);
    v[0] = (float)access, v[1] = (float)tariff, v[2] = (float)prizes[0], v[3] = (float)prizes[1];
    v[4] = (float)prizes[2];
    for (i = 0; i < 5; i++)
        moneyText(v[i], s_money[i], 0x40);
    if (!p || !plrTrackOpen(p, track)) {
        done = 1;
        if (track == 9 && plrTracksDone(p, &done) && !done)
            _snprintf(s_line[2], 0x7f, "%s", crsConvertPtr(0x9fe7));
        else
            _snprintf(s_line[2], 0x7f, "%s", crsConvertPtr(0x9fe6));
    } else if (p->tracks[track].races_ && p->tracks[track].place >= 0 && p->tracks[track].place < 6) {
        _snprintf(s_line[2], 0x7f, crsConvertPtr(0x9fe5), placeText(p->tracks[track].place));
    } else {
        _snprintf(s_line[2], 0x7f, "%s", crsConvertPtr(0x9fe4));
    }
    _snprintf(s_line[0], 0x7f, crsConvertPtr(0x9fe2), access, s_money[1]);
    _snprintf(s_line[1], 0x7f, crsConvertPtr(0x9fe3), s_money[2], s_money[3], s_money[4]);
    for (i = 0; i < 3; i++)
        s_line[i][0x7f] = 0;
    gmrStaticSetText(a, (UINT_PTR)"%s\n%s\n%s", s_line[0], s_line[1], s_line[2]);
}

/* @ 0x4bf610  the places from Settings\dlgCHAMP: staticMapName (0x777), tableMain (0x775), staticMapInfo (0x778)
 * (table 0x56e358), the table's header and row heights and its first four columns' widths (the fifth the rest) */
static int layout(GMPGROUP *g)
{
    static const struct {
        int id;
        unsigned cls;
        const char *name;
    } map[3] = {{CH_NAME, GMR_STT, "staticMapName"}, {CH_TABLE, GMR_TBL, "tableMain"},
                {CH_INFO, GMR_STT, "staticMapInfo"}};
    GMPADDR *a, *t;
    char key[0x80];
    float head, w[5];
    int i;
    for (i = 0; i < 3; i++) {
        if (!(a = gmpGroupFind(g, map[i].cls, map[i].id)) || !gmrDialogLayout(a, "dlgCHAMP", map[i].name))
            return 0;
    }
    if (!(t = table(g)) || !setGetFloat("dlgCHAMP", "tableMainHeadHeight", &head))
        return 0;
    gmrTableSetHeadHeight(t, head);
    if (!setGetFloat("dlgCHAMP", "tableMainItemHeight", &s_itemHeight))
        return 0;
    gmrTableSetRowHeights(t, s_itemHeight);
    w[4] = 1.0f;
    for (i = 0; i < 4; i++) {
        sprintf(key, "tableMainColWidht%i", i);         /* (sic, 0x56e40c) */
        if (!setGetFloat("dlgCHAMP", key, &w[i]))
            return 0;
        w[4] = w[4] - w[i];
    }
    if (!(0.0f <= w[4] && w[4] < 1.0f))
        return 0;
    gmrTableSetWidths(t, w);
    return 1;
}

/* @ 0x4beab0  the card, 0x279, the chosen track's texts, the places */
static int refresh(GMPGROUP *g)
{
    gmrPlayerCardSet(g, plrGetCurrent(), 0);
    gmpGroupBroadcast(g, 0x279, NULL, 0, NULL);
    showTrack(g);
    refreshPlaces(g);
    return 1;
}

/* @ 0x4be830  the track page's widgets: the card, the table with its header, the name and info statics, the
 * layout; the chosen track moved to the last open one before the first closed one when it is closed; the New
 * championship button (slot 4) slides in */
static int pageCreate(GMPGROUP *g)
{
    static const unsigned widths[5] = {0x3e4ccccd, 0x3e4ccccd, 0x3e23d70a, 0x3e23d70a, 0x3e8f5c29};
    static const unsigned tableRect[4] = {0x3dd9999a, 0x3ec6d3a0, 0x3f280000, 0x3f444444};      /* 0x56e3a8 */
    static const unsigned nameRect[4] = {0x3e11eb85, 0x3f43d70a, 0x3f28a3d7, 0x3f54e81b};
    static const unsigned infoRect[4] = {0x3e11eb85, 0x3f592c60, 0x3f28a3d7, 0x3f800000};
    PLAYER *p = plrGetCurrent();
    GMPADDR *t, *a;
    float w[5], r[4];
    int i;
    gmrPlayerCardCreate(g);                     /* 0x4a7030(g, current, 0) */
    t = gmpGroupCreateMember(g, GMR_TBL, CH_TABLE, 0x2006);
    for (i = 0; i < 4; i++)
        r[i] = kf(tableRect[i]);
    gmpSetRect(t, r);
    for (i = 0; i < 5; i++)
        w[i] = kf(widths[i]);
    gmrTableSetup(t, NULL, 5, w, 0x500000, 1);
    gmrTableSetHeader(t, kf(0x3e23d70a), 0);
    gmrTableSetHeadCell(t, 0, g_fontSmash26, 0x100001, 0xffffffffu, 0, 0x9fc4);
    gmrTableSetHeadCell(t, 1, g_fontSmash26, 0x110001, 0xffffffffu, 0, 0x9fc5);
    gmrTableSetHeadCell(t, 2, g_fontSmash26, 0x110001, 0xffffffffu, 0, 0x9fc6);
    gmrTableSetHeadCell(t, 3, g_fontSmash26, 0x110001, 0xffffffffu, 0, 0x9fc7);
    gmrTableSetHeadCell(t, 4, g_fontSmash26, 0x110001, 0xffffffffu, 0, 0x9fc8);
    fillTable(g);
    a = gmpGroupCreateMember(g, GMR_STT, CH_NAME, 6);
    for (i = 0; i < 4; i++)
        r[i] = kf(nameRect[i]);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffffffu, 0);
    gmrStaticSetLine(a, 0x400000, (int)0xffffffff);
    a = gmpGroupCreateMember(g, GMR_STT, CH_INFO, 6);
    for (i = 0; i < 4; i++)
        r[i] = kf(infoRect[i]);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash20, 0x20001, 0xffffffffu, 0);
    layout(g);
    gmrPlayerCardLayout(g);                     /* 0x4a7670 */
    if (!plrTrackOpen(p, gsGetTrack())) {
        for (i = 0; i < 10 && plrTrackOpen(p, i); i++)
            ;
        i--;
        gsSetTrack(i < 0 ? 0 : i > 9 ? 9 : i);
    }
    gmrDialogButton(g, 4, 0x2745, CH_NEW, 1, 1, 0);
    gmpSendMsg(gmpGroupFind(g, GMR_BTN, CH_NEW), 0x267, NULL, NULL);
    refresh(g);
    return 1;
}

/* @ 0x4beaf0 */
static void pageDestroy(GMPGROUP *g)
{
    gmpDestroyAddressPtr(table(g));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMP_FOURCC('&', 'V', 'S', 'B'), CH_VSB));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, CH_NAME));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, CH_INFO));
    gmrPlayerCardDestroy(g);                    /* 0x4a7590 */
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_BTN, CH_NEW));
}

/* the header's Race button, its sound (0x4ddcf0(5, id)) */
static int headerId(GMPGROUP *g)
{
    GMPADDR *b = gmrDialogHeaderButton(g);
    return b ? b->nmb : 0;
}

/* @ 0x4beb80  GMP_NOTIFY of the screen (and the table's double click with the header button): Race, Back, the
 * tabs, Garage, New championship, Training */
static int notify(GMPGROUP *g, GMPADDR *from)
{
    PLAYER *p;
    int id = from ? from->nmb : 0, track, access = 0, tariff = 0, done;
    switch (id) {
    case 0x76d:
        p = plrGetCurrent();
        if (!p || (track = gsGetTrack()) < 0 || track > 9)
            return 0;
        trackCosts(track, &access, &tariff, NULL);
        if (!plrTrackOpen(p, track)) {
            done = 1;
            if (gsGetTrack() == 9)
                plrTracksDone(p, &done);
            gmrMessageBox(g, done ? 0x9fe0 : 0x9fe1, 10000, 0, 0);
            return 1;
        }
        if (p->points < tariff) {               /* the cash (+0x11c) against the fee */
            gmrMessageBox(g, 0x9fd7, 10000, 0, 0);
            return 1;
        }
        gsSetMode(5);
        if (!raceVerify()) {
            gmrMessageBox(g, 0x2a83, 10000, 0, 0x26c);
            return 1;
        }
        gmrPlaySound(5, id);
        gmpSendMsg(g->addr, 0x26d, (void *)(INT_PTR)-1, NULL);
        return 1;
    case 0x76e:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
        return 1;
    case 0x76f:
    case 0x770:
    case 0x771:
        if (id > 0 && id != s_page && s_page >= CH_FIRST && s_page <= CH_LAST)
            gmrDialogTimer(g, 0.5f, 0x270, NULL, 0x271, (void *)(INT_PTR)id);
        return 1;
    case 0x772:                                 /* slide out, then 0x26a opens the garage screen 0x4c6000 */
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26a, (void *)menuGarageProc);
        return 1;
    case CH_NEW:
        if (plrGetCurrent())
            gmrMessageBox(g, 0x9fdf, 0x2718, 0x2719, CH_NEW);
        return 1;
    case CH_TRAIN:
        gmrPlaySound(5, headerId(g));
        gmrDialogTimer(g, 0.5f, 0x270, NULL, 0x271, (void *)(INT_PTR)-2);
        return 1;
    }
    return 1;
}

/* @ 0x4be740  the track page */
static int pageTracks(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    switch (msg) {
    case 0x7a:                                  /* a double click on the table: as Race */
        notify(g, gmrDialogHeaderButton(g));
        return 1;
    case GMP_INIT_DIALOG:
        if (!pageCreate(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        pageDestroy(g);
        return 1;
    case GMP_SCREEN_TOP:
        refresh(g);
        return 1;
    case GMP_NOTIFY:                            /* @ 0x4bee30  another row: that track */
        if (from && from->nmb == CH_TABLE && param) {
            gsSetTrack(*(const int *)param);
            showTrack(g);
        }
        return 1;
    case 0x270:                                 /* the page fades out: New championship slides out */
        gmpSendMsg(gmpGroupFind(g, GMR_BTN, CH_NEW), 0x268, NULL, NULL);
        return 1;
    }
    return 1;
}

/* the pages (table 0x56e398: 0x4be740 the tracks, 0x4cab20 Map and info, 0x4d8160 Track stats) */
static int pageProc(int page, int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    if (page == CH_FIRST)
        return pageTracks(msg, from, param, g, self);
    if (page == CH_FIRST + 1)
        return menuMapInfoProc(msg, from, param, g, self);
    if (page == CH_FIRST + 2)
        return menuTrackStatProc(msg, from, param, g, self);
    return 1;
}

/* the race's level with its entry script (0x4be645 Training; the pre-race screen's start 0x4c0646 is menuchrace.c's) */
static void loadRace(const char *entry)
{
    char level[0x20];
    trackInfo(gsGetTrack(), NULL, level, NULL, NULL, NULL);
    gmpCloseScreens(0);
    gmsiSetMode(2);                             /* 0x4e5070(2) */
    musicStop();
    logLevel(2, "Championship: mode %i, track %i (%s), entry %s\n", gsGetMode(), gsGetTrack(), level, entry);
    gmLoadMap(level, entry);
}

/* @ 0x4be430  0x266 with New championship's id: the profile starts again; the last owned car and the last open
 * track are chosen; saved */
static void newChampionship(GMPGROUP *g)
{
    PLAYER *p = plrGetCurrent();
    int i;
    if (!p)
        return;
    plrInitNew(p);
    p->car = 0;
    for (i = 0; i < 3; i++)
        if (p->cars[i].owned)
            p->car = i;
    gsSetCar(p->car);
    p->track = 0;
    for (i = 0; i < 10; i++)
        if (plrTrackOpen(p, i))
            p->track = i;
    gsSetTrack(p->track);
    showTrack(g);
    if (!plrSave(p))
        gmrMessageBox(g, 0x2a84, 10000, 0, 0);
    logLevel(2, "players: new championship %s (%s)\n", p->name, p->path);
    luaEvProfile("newchampionship", p->name);
    refresh(g);
}

/* Refresh the optional slot when returning from a page after a script reload. */
static void modButton(GMPGROUP *g)
{
    char name[64];
    GMPADDR *a = gmpGroupFind(g, GMR_BTN, CH_MOD);
    luaMenuLabel(LUA_MENU_CHAMP, name, sizeof(name));
    if (a && !name[0])
        gmpDestroyAddressPtr(a);
    else if (a)
        gmrButtonSetText(a, (UINT_PTR)name);
    else if (name[0]) {
        gmrDialogButton(g, 5, (UINT_PTR)name, CH_MOD, 1, 0, 0);
        /* (made while the screen is up it has missed the slide-in) */
        gmpSendMsg(gmpGroupFind(g, GMR_BTN, CH_MOD), 0x267, NULL, NULL);
    }
}

/* @ 0x4be260 */
int menuChampProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    PLAYER *p;
    switch (msg) {
    case GMP_INIT_DIALOG:
        gmrDialogHeader(g, 0x2743, 0x76c, 0x2717, 0x76d, 0x2716, 0x76e);
        gmrDialogButton(g, 0, 0x2743, 0x76f, 1, 0, 1);
        gmrDialogButton(g, 1, 0x2720, 0x770, 1, 0, 1);
        gmrDialogButton(g, 2, 0x2721, 0x771, 1, 0, 1);
        gmrDialogButton(g, 3, 0x2744, 0x772, 1, 0, 0);
        modButton(g);
        gmrDialogButton(g, 6, 0x2746, CH_TRAIN, 1, 1, 0);
        g_gameFlags |= 0x100;                   /* 0x4be37f */
        gsSetMode(5);
        s_page = menuTestPage(CH_FIRST, CH_LAST);   /* (CH_FIRST; the test aid RCCARSRE_PAGE) */
        gmrDialogSelectTab(g, s_page - CH_FIRST);
        break;
    case GMP_TERM_DIALOG:                       /* the choices into the profile */
        if ((p = plrGetCurrent()) != NULL) {
            p->car = gsGetCar();
            p->track = gsGetTrack();
            menuMainStartShots();
        }
        break;
    case GMP_SCREEN_TOP:
        if (!(p = plrGetCurrent()))
            return 0;
        gmrPlayerCardSet(g, p, 0);
        modButton(g);
        raceButtonState(g);
        break;
    case GMP_NOTIFY:
        if (from && from->nmb == CH_MOD) {
            luaMenuSelect(LUA_MENU_CHAMP);
            return 0;
        }
        if (!notify(g, from))
            return 0;
        break;
    case 0x266:                                 /* a message box answered Yes: param = its id */
        if (param) {
            int id = *(const int *)param;
            trackCosts(gsGetTrack(), NULL, NULL, NULL);
            if (id == 0x26c)
                pageProc(s_page, GMP_INIT_DIALOG, NULL, NULL, g, self);
            else if (id == 0x76d)               /* (no message box of the screen has this id) */
                gmrDialogTimer(g, 0.5f, 0x270, NULL, 0x271, (void *)(INT_PTR)-1);
            else if (id == CH_NEW)
                newChampionship(g);
        }
        break;
    case 0x26a:                                 /* after sliding out: the garage */
        if (param)
            gmpPushScreen(gmrDialogProc, param, 6);
        break;
    case 0x26b:
        g_gameFlags &= ~0x100u;
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    case 0x26d:
        if ((INT_PTR)param == -2) {             /* Training: the track's race at once */
            s_page = 0;
            loadRace("RaceEntry");
        } else {
            menuChampRaceShow();                /* 0x43fa50(0x4de690, 0x4c04d0, 4, -1): the pre-race screen */
        }
        break;
    case 0x271:                                 /* the page faded out: Training (-2) or another page */
        pageProc(s_page, GMP_TERM_DIALOG, NULL, NULL, g, self);
        if ((INT_PTR)param == -2) {
            plrGetCurrent();
            gsGetTrack();
            gsSetMode(4);
            if (!raceVerify())
                gmrMessageBox(g, 0x9fd4, 10000, 0, 0x26c);
            else
                gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26d, (void *)(INT_PTR)-2);
        } else {
            s_page = (int)(INT_PTR)param;
            pageProc(s_page, GMP_INIT_DIALOG, NULL, NULL, g, self);
            gmrDialogSelectTab(g, s_page - CH_FIRST);
        }
        break;
    case 0x279:                                 /* Training only on an open track; the Race button */
        gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, CH_TRAIN), plrTrackOpen(plrGetCurrent(), gsGetTrack()));
        raceButtonState(g);
        break;
    }
    if (s_page >= CH_FIRST && s_page <= CH_LAST)
        pageProc(s_page, msg, from, param, g, self);
    return 1;
}
