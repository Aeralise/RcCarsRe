/* The Garage screen (handler 0x4c6000; opened by the Quick race / Ghost race screens' Garage button 0x70e through
 * 0x4d3420 and by the championship's 0x4beb80): the header "Garage" (0x2744) with its big button (id 0x7d1, made
 * selectable by hand) and the small Back (0x7d2), four radio tabs - Select car (0x7d3, page 0x4d5430), Upgrade
 * booster (0x7d4, 0x4d44e0), Upgrade engine (0x7d5, 0x4d65d0), Upgrade tires (0x7d6, 0x4d6ec0); page table 0x56cf08 +
 * id * 4 - and the car preview block (0x49ee40: the turning car, its description, the player's cash). The current
 * page (0x14a48ec) gets every message of the screen. Another tab fades the page out (0x270) and swaps it (0x271);
 * both header buttons slide the screen out (0x268) and pop it (0x26b).
 * Select car: the car's enum (`&ENM` 0x898), its upgrades and price or sell value, Next skin (0x89e), Buy car (0x89f),
 * Sell car (0x8a0); the tabs and both header buttons only for an owned car. The upgrade pages share their widgets
 * (0x4d4790, 0x4d4b00, 0x4d4c80): an enum of the three levels (0x9c7) with the part's picture (`&SHS` 0x9c6), name
 * and description, status texts, Upgrade (0x9c4) and Downgrade (0x9c5); a part bought blinks on the car for five
 * seconds (the old part every other 0.2 s). Prices: src\game\garageprice.c. Every purchase and sale is saved at once
 * (0x4e7fe0 = plrSave: into <exe dir>\Saves\Players only).
 * Modern (Lua API 1.15, the user's wish 2026-11-21; [Mods] ModGarage=1): the mods' cars and bodies registered with a
 * price are in the Select car list too (each body after its car, src\modern\modcars.c modGarageList); the pages
 * then work on the shown "look" (s_look): its own record, prices, levels, descriptions and preview, its purchases in
 * <Saves>\ModCars (modGarage*), never in the .scp. With no such look every path below is the original's. */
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
#include "carsetup.h"
#include "players.h"
#include "settings.h"
#include "garage.h"
#include "menutest.h"
#include "r3dscene.h"
#include "r3dobj.h"
#include "modcars.h"

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

static GMPADDR *member(GMPGROUP *g, unsigned cls, int id, unsigned flags, const float *r)
{
    GMPADDR *a = gmpGroupCreateMember(g, cls, id, flags);
    gmpSetRect(a, r);
    return a;
}

static void destroyMember(GMPGROUP *g, unsigned cls, int id)
{
    GMPADDR *a = gmpGroupFind(g, cls, id);
    if (a)
        gmpDestroyAddressPtr(a);
}

/* the selectable flag set or cleared in place (the original's `or / and [addr + 0xc], 0x2000`: the focus is not moved) */
static void setSelectableFlag(GMPADDR *a, int on)
{
    if (!a || a->magic != GMP_MAGIC)
        return;
    if (on)
        a->flags |= GMPA_SELECTABLE;
    else
        a->flags &= ~GMPA_SELECTABLE;
}

static int isFocused(GMPADDR *a)
{
    return a && a->magic == GMP_MAGIC && (a->flags & GMPA_FOCUSED);
}

typedef struct LAYOUTKEY {          /* 0x10 bytes: id, class, key, unused */
    int id;
    unsigned cls;
    const char *key;
} LAYOUTKEY;

static int layoutTable(GMPGROUP *g, const LAYOUTKEY *t, const char *section)
{
    GMPADDR *a;
    for (; t->key; t++) {
        if (!(a = gmpGroupFind(g, t->cls, t->id)))
            return 0;
        if (!gmrDialogLayout(a, section, t->key))
            return 0;
    }
    return 1;
}

/* ================= the car preview block (0x49ee40 .. 0x49f7c0) ================= */

static const LAYOUTKEY s_commKeys[] = {         /* 0x56b5c0 */
    {0xbb8, GMR_STT, "staticCarExplain"}, {0xbb9, GMR_APV, "animCarPreview"}, {0xbba, GMR_STT, "staticCarName"},
    {0xbbb, GMR_STT, "staticPlayerCash"}, {0xbbc, GMR_STT, "staticCashText"}, {0, 0, NULL}};
static const LAYOUTKEY s_commSplitKeys[] = {    /* 0x56b650 (the split screen's second car) */
    {0xbbd, GMR_APV, "animCarPreviewSplit"}, {0xbbe, GMR_STT, "staticCarNameSplit"}, {0, 0, NULL}};

static char s_commName[0x100];      /* 0x1498558 */
static char s_commClass[0x100];     /* 0x1499958 */
static char s_commText[0x100];      /* 0x1498b58 */
static char s_commExplain[0x400];   /* 0x1497d58 */

/* @ 0x49f7c0  the block's widgets; `cash` adds the "Your cash" title; screen 0x14b4 (split screen) places the car
 * elsewhere */
static int commWidgets(GMPGROUP *g, int cash, int screen)
{
    float r[4], s[4];
    double t;
    GMPADDR *a;
    if (screen == 0x14b4) {
        r[0] = 0.0f, r[1] = kf(0x3d4ccccd), r[2] = kf(0x3f0ccccd), r[3] = kf(0x3f266667);
    } else {
        r[0] = kf(0x3d0f5c29), r[1] = kf(0x3d005761), r[2] = kf(0x3f2a3d71), r[3] = kf(0x3f340da7);
    }
    member(g, GMR_APV, 0xbb9, 0x1006, r);
    r[0] = kf(0x3e133333), r[1] = kf(0x3e000000), r[2] = kf(0x3ec00000), r[3] = kf(0x3e2aaaab);
    a = member(g, GMR_STT, 0xbbc, 6, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 0);
    if (cash) {
        gmrStaticSetLine(a, 0x400000, 0xffffff);
        gmrStaticSetText(a, 0xa21d);
    }
    s[0] = (float)((double)r[2] + (double)kf(0x3c99999a));                          /* + 0.01875 */
    s[2] = (float)((double)r[2] + (double)s[0] + (double)kf(0x3e19999a));            /* + 0.15 */
    s[1] = (float)((double)r[1] + (double)kf(0x3c088889));                          /* + 1/120 */
    s[3] = (float)((double)r[3] + (double)kf(0x3c088889));
    a = member(g, GMR_STT, 0xbbb, 6, s);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 0);
    t = (double)r[3] + (double)kf(0x3c888889);                                     /* + 1/60 (fst) */
    s[0] = r[0], s[1] = (float)t, s[2] = r[2], s[3] = (float)(t + (double)kf(0x3d2aaaab));   /* + 1/24 */
    a = member(g, GMR_STT, 0xbba, 6, s);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 0);
    gmrStaticSetText(a, 0xa21c);
    gmrStaticSetLine(a, 0x400000, -1);
    r[0] = kf(0x3ed66666), r[1] = kf(0x3e947ae1), r[2] = kf(0x3f2ccccd), r[3] = kf(0x3f2aaaab);
    a = member(g, GMR_STT, 0xbb8, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 0x20003, 0xd0d0d0, 2);
    return 1;
}

/* @ 0x49f540  the block's places from Settings\dlgCARSCOMM; the split screen's car moved down by "shift2" (the
 * garage has none: the loop stops at its first missing widget, as the original's) */
static int commLayout(GMPGROUP *g)
{
    const LAYOUTKEY *t;
    GMPADDR *a;
    float r[4], shift;
    int v;
    if (!layoutTable(g, s_commKeys, "dlgCARSCOMM"))
        return 0;
    if (!setGetInt("dlgCARSCOMM", "shift2", &v))
        return 0;
    shift = (float)((double)v * (double)kf(0x3ada740e));                           /* 1/600 */
    for (t = s_commSplitKeys; t->key; t++) {
        if (!(a = gmpGroupFind(g, t->cls, t->id)) || !gmrDialogLayout(a, "dlgCARSCOMM", t->key))
            return 0;
        gmpGetRect(a, r);
        r[1] = (float)((double)r[1] + (double)shift);
        r[3] = (float)((double)r[3] + (double)shift);
        gmpSetRect(a, r);
    }
    return 1;
}

/* @ 0x49ee90  the car `car` of the player in the preview (with the profile's upgrades), its description, the player's
 * cash; the "Car" title grey (grey != 0) or white */
int gmrCarsCommSet(GMPGROUP *g, PLAYER *p, int car, int grey)
{
    GMPADDR *a;
    unsigned c;
    s_commText[0] = s_commClass[0] = s_commName[0] = 0;
    if (!carInfo(car, s_commName, s_commClass, NULL, s_commText, NULL) || !p)
        return 0;
    a = gmpGroupFind(g, GMR_APV, 0xbb9);
    carSetupPlayer(p, car);
    gmrApvSet(a, g_menuCar[car], g_menuCam[car]);
    sprintf(s_commExplain, "%s", s_commText);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, 0xbb8), (UINT_PTR)s_commExplain);
    a = gmpGroupFind(g, GMR_STT, 0xbba);
    c = gmpGetColor(a);
    gmpSetColor(a, grey ? ((c & 0xffd0d0d0u) | 0xd0d0d0u) : (c | 0xffffffu));
    moneyText((float)p->points, s_commExplain, 0x400);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, 0xbbb), (UINT_PTR)s_commExplain);
    return 1;
}

/* ---- (modern, Lua API 1.15) the garage's "look": 0 .. 2 the game's car, else an added car / body sold in the garage
 * (src\modern\modcars.c); it drives as its base car gsGetCar() ---- */
static int s_look;                  /* the look the garage shows */
static PLAYERCAR s_noRec;           /* (a look that is no longer sold: an empty record) */
static char s_lookDesc[0x400], s_lookCash[0x40];

static PLAYERCAR *lookRec(PLAYER *p, int look)
{
    PLAYERCAR *c;
    if (look >= 0 && look <= 2)
        return &p->cars[look];
    if ((c = modGarageRec(p, look)) != NULL)
        return c;
    memset(&s_noRec, 0, sizeof(s_noRec));
    return &s_noRec;
}

/* the block for the look: a game car's is 0x49ee90's; an added one shows its own preview with the record's parts
 * and paint, its description and the player's cash */
static int commSet(GMPGROUP *g, PLAYER *p, int look, int grey)
{
    struct R3DINST *v;
    GMPADDR *a;
    unsigned c;
    int car = modLookBase(look);
    if (look >= 0 && look <= 2)
        return gmrCarsCommSet(g, p, look, grey);
    if (!p || car < 0 || !(v = modGaragePreview(look, lookRec(p, look))))
        return gmrCarsCommSet(g, p, car < 0 ? 0 : car, grey);
    gmrApvSet(gmpGroupFind(g, GMR_APV, 0xbb9), v, g_menuCam[car]);
    modLookDesc(look, s_lookDesc, sizeof(s_lookDesc));
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, 0xbb8), (UINT_PTR)s_lookDesc);
    a = gmpGroupFind(g, GMR_STT, 0xbba);
    c = gmpGetColor(a);
    gmpSetColor(a, grey ? ((c & 0xffd0d0d0u) | 0xd0d0d0u) : (c | 0xffffffu));
    moneyText((float)p->points, s_lookCash, sizeof(s_lookCash));
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, 0xbbb), (UINT_PTR)s_lookCash);
    return 1;
}

/* the look the garage opens with: the chosen added look when it is sold and drives as the game system's car */
static int startLook(void)
{
    int look = modLookSelected();
    if (modGarageOn() && look > 2 && modGarageSold(look) && modLookBase(look) == gsGetCar())
        return look;
    return gsGetCar();
}

/* @ 0x49ee40  the block: widgets, places, the car (the original passes the screen's id, 0x7d0 for the garage) */
int gmrCarsCommCreate(GMPGROUP *g, PLAYER *p, int car, int screen)
{
    commWidgets(g, 1, screen);
    commLayout(g);
    return gmrCarsCommSet(g, p, car, 1);
}

/* @ 0x49f170  the "Car" title and the description grey (grey != 0) or white */
int gmrCarsCommGrey(GMPGROUP *g, int grey)
{
    static const int ids[2] = {0xbba, 0xbb8};
    int i;
    for (i = 0; i < 2; i++) {
        GMPADDR *a = gmpGroupFind(g, GMR_STT, ids[i]);
        unsigned c = gmpGetColor(a);
        gmpSetColor(a, grey ? ((c & 0xffd0d0d0u) | 0xd0d0d0u) : (c | 0xffffffu));
    }
    return 1;
}

/* @ 0x49ee70  the block's widgets without the "Your cash" title and without a layout (the network lobby's Car setup
 * passes 0x14b4: the split screen's place of the car) */
int gmrCarsCommWidgets(GMPGROUP *g, int screen)
{
    commWidgets(g, 0, screen);
    return 1;
}

static char s_partsName[0x100];     /* 0x1499358 */
static char s_partsClass[0x100];    /* 0x1497c58 */
static char s_partsExplain[0x100];  /* 0x1498758 (only emptied: the description stays empty) */
static char s_partsText[0x400];     /* 0x1498f58 */

/* @ 0x49efd0  car `car` in the preview with the given parts (not the profile's), an empty description and cash
 * line; the "Car" title grey (grey != 0) or white */
int gmrCarsCommParts(GMPGROUP *g, int car, int engine, int booster, int tires, int paint, int grey)
{
    GMPADDR *a;
    unsigned c;
    if (!g || car < 0 || car >= 3 || engine < 0 || engine >= 4 || booster < 0 || booster >= 4 || tires < 0 ||
        tires >= 4 || paint < 0 || paint >= 4)
        return 0;
    s_partsExplain[0] = s_partsClass[0] = s_partsName[0] = 0;
    if (!carInfo(car, s_partsName, s_partsClass, NULL, NULL, NULL))
        return 0;
    a = gmpGroupFind(g, GMR_APV, 0xbb9);
    carSetup(1, -1, g_menuCar[car], g_menuCar[car], car, (unsigned)engine, (unsigned)booster, (unsigned)tires,
             (unsigned)paint);
    if (g_menuCar[car])             /* (rebuild: the model's transforms again, as 0x4acb20 / 0x4acba0 do) */
        objSetDirty(g_menuCar[car]->root, 0xffffffffu);
    gmrApvSet(a, g_menuCar[car], g_menuCam[car]);
    sprintf(s_partsText, "%s", s_partsExplain);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, 0xbb8), (UINT_PTR)s_partsText);
    a = gmpGroupFind(g, GMR_STT, 0xbba);
    c = gmpGetColor(a);
    gmpSetColor(a, grey ? ((c & 0xffd0d0d0u) | 0xd0d0d0u) : (c | 0xffffffu));
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, 0xbbb), (UINT_PTR)"");
    return 1;
}

/* @ 0x49f780  the turning car shown (on) or hidden */
int gmrCarsCommShow(GMPGROUP *g, int on)
{
    GMPADDR *a;
    if (!g || !(a = gmpGroupFind(g, GMR_APV, 0xbb9)))
        return 0;
    gmrApvHide(a, on == 0);
    return 1;
}

/* @ 0x49f210 */
int gmrCarsCommDestroy(GMPGROUP *g)
{
    destroyMember(g, GMR_APV, 0xbb9);
    destroyMember(g, GMR_STT, 0xbb8);
    destroyMember(g, GMR_STT, 0xbba);
    destroyMember(g, GMR_STT, 0xbbb);
    destroyMember(g, GMR_STT, 0xbbc);
    return 1;
}

/* ================= Select car (0x4d5430 .. 0x4d6480) ================= */

enum { SC_CAR = 0x898, SC_INFO_LEFT, SC_INFO_RIGHT, SC_UPGRADES, SC_STATUS, SC_PRICE, SC_SKIN, SC_BUY, SC_SELL };

static const LAYOUTKEY s_setCarKeys[] = {       /* 0x56fbe8 */
    {SC_CAR, GMR_ENM, "enumCar"}, {SC_INFO_LEFT, GMR_STT, "staticCarInfoLeft"},
    {SC_INFO_RIGHT, GMR_STT, "staticCarInfoRight"}, {SC_UPGRADES, GMR_STT, "staticUpgrades"},
    {SC_STATUS, GMR_STT, "staticStatus"}, {SC_PRICE, GMR_STT, "staticPrice"}, {0, 0, NULL}};

static char s_scBooster[0x20], s_scEngine[0x20], s_scTires[0x20];  /* 0x14a90a4 / 0x14a91a4 / 0x14a92a4 */
static char s_scText[0x100];        /* 0x14a8be4 .. (the parts' descriptions, not shown) */
static char s_scPrice[0x20];        /* 0x14a93a4 */
static char s_scCarSell[0x20];      /* 0x14a8bc4 */
static char s_scPartsSell[0x20];    /* 0x14a93c4 */
static char s_scQuestion[0x400];    /* 0x14a8fa4 */

static int selectedCar(GMPGROUP *g)
{
    GMPADDR *a = gmpGroupFind(g, GMR_ENM, SC_CAR);
    return gmrEnumGetValue(a, gmrEnumGetIndex(a));
}

/* @ 0x4d6480  the header's buttons (Back and the big one) only for an owned car */
static int scHeaderButtons(GMPGROUP *g)
{
    GMPADDR *back = gmrDialogBackButton(g), *big;
    PLAYER *p;
    int car;
    if (!g || !back)
        return 0;
    p = plrGetCurrent();
    car = gsGetCar();
    if (s_look > 2)                     /* (modern 1.15: a shown added look's own record) */
        car = -1;
    gmpGroupSetSelectable(g, back, car >= 0 ? p->cars[car].owned : lookRec(p, s_look)->owned);
    if (!(big = gmrDialogHeaderButton(g)))
        return 0;
    gmpGroupSetSelectable(g, big, car >= 0 ? p->cars[car].owned : lookRec(p, s_look)->owned);
    return 1;
}

/* @ 0x4d5b60  the chosen car: the preview, its upgrades, its price or sell value, the buttons */
static int scUpdate(GMPGROUP *g)
{
    int car = selectedCar(g), price, i, look = car;
    PLAYER *p = plrGetCurrent();
    PLAYERCAR *c;
    GMPADDR *a;
    if (!p)
        return 0;
    if (look > 2) {                     /* (modern 1.15: an added look; the game system gets the car it drives as) */
        car = modLookBase(look);
        if (car < 0)
            car = look = 0;
    }
    s_look = look;
    if (modGarageOn())
        modLookSelect(look);
    commSet(g, p, look, 1);
    gsSetCar(car);
    c = lookRec(p, look);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, SC_INFO_LEFT), 0x9f70);
    a = gmpGroupFind(g, GMR_STT, SC_INFO_RIGHT);
    boosterInfo(car, c->owned ? c->value[0] : 0, NULL, s_scBooster, NULL, s_scText);
    engineInfo(car, c->owned ? c->value[1] : 0, NULL, s_scEngine, NULL, s_scText);
    tiresInfo(car, c->owned ? c->value[2] : 0, NULL, s_scTires, NULL, s_scText);
    gmrStaticSetText(a, 0x9f71, s_scBooster, s_scEngine, s_scTires);
    a = gmpGroupFind(g, GMR_STT, SC_STATUS);
    if (!c->owned) {
        price = 0;
        modGarageCarPrice(look, &price);        /* (garageCarPrice for the game's cars) */
        moneyText((float)price, s_scPrice, sizeof(s_scPrice));
        if (p->points < price)
            gmrStaticSetText(a, (UINT_PTR)crsConvertPtr(0x9f68));
        else
            gmrStaticSetText(a, (UINT_PTR)crsConvertPtr(0x9f67), s_scPrice);
        gmrStaticSetText(gmpGroupFind(g, GMR_STT, SC_PRICE), (UINT_PTR)crsConvertPtr(0x9f69), s_scPrice);
    } else {
        gmrStaticSetText(a, (UINT_PTR)"");
        moneyText((float)modGarageSellValue(p, look), s_scPrice, sizeof(s_scPrice));     /* (garageSellValue) */
        gmrStaticSetText(gmpGroupFind(g, GMR_STT, SC_PRICE), (UINT_PTR)crsConvertPtr(0x9f6a), s_scPrice);
    }
    if (look <= 2 && c->owned)                  /* (modern: an added look's preview is commSet's, above) */
        carSetup(1, -1, g_menuCar[car], g_menuCar[car], car, (unsigned)c->value[1], (unsigned)c->value[0],
                 (unsigned)c->value[2], (unsigned)c->value[3]);
    else if (look <= 2)
        carSetup(1, -1, g_menuCar[car], g_menuCar[car], car, 0, 0, 0, 0);
    gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, SC_SKIN), c->owned && (look <= 2 || modLookPaints(look) > 1));
    a = gmpGroupFind(g, GMR_BTN, SC_BUY);
    if (!c->owned) {
        setSelectableFlag(a, 1);
        for (i = 1; i < 5; i++)                 /* the upgrade tabs and Next skin */
            gmpGroupSetSelectable(g, gmrDialogSlotButton(g, i), 0);
    } else {
        gmpGroupSetSelectable(g, a, 0);
        for (i = 1; i < 5; i++)                 /* (modern 1.15: a tab only when the look has levels of its part:
                                                 * slot 1 booster, 2 engine, 3 tires; 4 Next skin) */
            gmpGroupSetSelectable(g, gmrDialogSlotButton(g, i),
                                  look <= 2 || (i == 4 ? modLookPaints(look) > 1 : modGarageLevels(look, i - 1) > 0));
    }
    gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, SC_SELL), c->owned);
    scHeaderButtons(g);
    return 1;
}

/* @ 0x4d6420  the places from Settings\dlgSETCAR */
static int scLayout(GMPGROUP *g)
{
    return g ? layoutTable(g, s_setCarKeys, "dlgSETCAR") : 0;
}

/* @ 0x4d5a50  the game system's car chosen, the page filled */
static int scShowCar(GMPGROUP *g)
{
    gmrEnumSelectValue(gmpGroupFind(g, GMR_ENM, SC_CAR), s_look > 2 ? s_look : gsGetCar(), 0);  /* (modern: a look) */
    scUpdate(g);
    return 1;
}

static void slideIn(GMPGROUP *g, int id)
{
    gmpSendMsg(gmpGroupFind(g, GMR_BTN, id), 0x267, NULL, NULL);
}

static void slideOut(GMPGROUP *g, int id)
{
    gmpSendMsg(gmpGroupFind(g, GMR_BTN, id), 0x268, NULL, NULL);
}

/* @ 0x4d55f0  the page's widgets */
static int scCreate(GMPGROUP *g)
{
    char name[0x100];
    float r[4];
    GMPADDR *a;
    static const int order[3] = {0, 2, 1};
    int i;
    r[0] = kf(0x3d0f5c29), r[1] = kf(0x3d005761), r[2] = kf(0x3f2a3d71), r[3] = kf(0x3f340da7);
    a = member(g, GMR_STT, SC_STATUS, 6, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x110001, 0xffffff, 0);
    gmrStaticSetText(a, (UINT_PTR)"");
    gmrStaticSetBlink(a, 1.0f);
    r[0] = kf(0x3eb9999a), r[1] = kf(0x3e4e81b5), r[2] = kf(0x3f200000), r[3] = kf(0x3e792c60);
    a = member(g, GMR_ENM, SC_CAR, 0x2006, r);
    gmrEnumSetup(a, (UINT_PTR)"", NULL, 0.0f, 1);
    if (modGarageOn()) {                        /* (modern 1.15: the game's cars each with its sold bodies, then the
                                                 * sold added cars with theirs; the value is the look) */
        int looks[80], n = modGarageList(looks, 80);
        for (i = 0; i < n; i++) {
            name[0] = 0;
            if (looks[i] <= 2)
                carInfo(looks[i], name, NULL, NULL, NULL, NULL);
            else
                modLookName(looks[i], name, sizeof(name));
            gmrEnumAdd(a, (UINT_PTR)name, looks[i]);
        }
    } else
        for (i = 0; i < 3; i++) {               /* Overkill, Hummer, Buggy */
            name[0] = 0;
            carInfo(order[i], name, NULL, NULL, NULL, NULL);
            gmrEnumAdd(a, (UINT_PTR)name, order[i]);
        }
    gmrEnumSelect(a, 0, 0);
    gmrEnumSetSlide(a, 0x40000);
    gmrEnumSetValueWidth(a, kf(0x3f4ccccd));
    r[0] = kf(0x3e133333), r[1] = kf(0x3f2eeeef), r[2] = kf(0x3f19999a), r[3] = kf(0x3f39999a);
    a = member(g, GMR_STT, SC_UPGRADES, 6, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xd0d0d0, 0);
    gmrStaticSetLine(a, 0x400000, -1);
    gmrStaticSetText(a, 0x9f60);
    a = member(g, GMR_STT, SC_PRICE, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 0x220001, 0xd0d0d0, 2);
    r[0] = kf(0x3ec9999a), r[1] = kf(0x3f3b4e82), r[2] = kf(0x3f4b3334), r[3] = kf(0x3f5f258c);
    a = member(g, GMR_STT, SC_INFO_LEFT, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 1, 0xd0d0d0, 2);
    a = member(g, GMR_STT, SC_INFO_RIGHT, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 1, 0xd0d0d0, 2);
    gmrDialogButton(g, 4, 0x271c, SC_SKIN, 1, 1, 0);
    slideIn(g, SC_SKIN);
    gmrDialogButton(g, 6, 0x271d, SC_BUY, 1, 1, 0);
    slideIn(g, SC_BUY);
    gmrDialogButton(g, 7, 0x274c, SC_SELL, 1, 1, 0);
    slideIn(g, SC_SELL);
    scLayout(g);
    commLayout(g);
    scShowCar(g);
    return 1;
}

/* @ 0x4d5970 */
static void scDestroy(GMPGROUP *g)
{
    destroyMember(g, GMR_ENM, SC_CAR);
    destroyMember(g, GMR_STT, SC_INFO_LEFT);
    destroyMember(g, GMR_STT, SC_INFO_RIGHT);
    destroyMember(g, GMR_BTN, SC_SKIN);
    destroyMember(g, GMR_BTN, SC_BUY);
    destroyMember(g, GMR_BTN, SC_SELL);
    destroyMember(g, GMR_STT, SC_UPGRADES);
    destroyMember(g, GMR_STT, SC_STATUS);
    destroyMember(g, GMR_STT, SC_PRICE);
}

/* @ 0x4d5b20  the chosen car to the game system */
static int scStore(GMPGROUP *g)
{
    int look = selectedCar(g);
    if (look > 2) {                     /* (modern 1.15: an added look: the car it drives as, the look chosen) */
        if (modLookBase(look) < 0)
            return 1;
        modLookSelect(look);
        look = modLookBase(look);
    } else if (modGarageOn())
        modLookSelect(look);
    gsSetCar(look);
    return 1;
}

/* @ 0x4d5e90  Buy car: the question, or "not enough money" */
static int scAskBuy(GMPGROUP *g)
{
    int car = selectedCar(g), price = 0;
    PLAYER *p = plrGetCurrent();
    if (!p || lookRec(p, car)->owned)   /* (modern 1.15: `car` may be an added look: its own record and price) */
        return 0;
    modGarageCarPrice(car, &price);
    if (p->points < price) {
        gmrMessageBox(g, 0x9f6e, 10000, 0, 0);
        return 0;
    }
    gmrMessageBox(g, 0x9f6f, 0x2718, 0x2719, SC_BUY);
    return 1;
}

/* @ 0x4d5f40  Sell car: the question with the car's and the parts' sell values; refused when the player could buy no
 * car afterwards */
static int scAskSell(GMPGROUP *g)
{
    int car = selectedCar(g), carSell, booster = 0, engine = 0, tires = 0, part, cheapest, price, i;
    PLAYER *p = plrGetCurrent();
    PLAYERCAR *c;
    if (car > 2) {                      /* (modern 1.15: an added look: its car's and parts' sale; refused only when
                                         * the player would own nothing and could buy none of the game's cars) */
        if (!p || !(c = lookRec(p, car))->owned)
            return 0;
        modGarageCarSellPrice(car, &carSell);
        moneyText((float)carSell, s_scCarSell, sizeof(s_scCarSell));
        moneyText((float)(modGarageSellValue(p, car) - carSell), s_scPartsSell, sizeof(s_scPartsSell));
        sprintf(s_scQuestion, crsConvertPtr(0x9f61), s_scCarSell, s_scPartsSell);
        cheapest = 0x7fffffff;
        for (i = 0; i < 3; i++) {
            if (p->cars[i].owned)
                goto ask;
            price = 0;
            garageCarPrice(i, &price);
            if (price <= cheapest)
                cheapest = price;
        }
        if (!modGarageOwnsOther(p, car) && p->points + modGarageSellValue(p, car) < cheapest) {
            gmrMessageBox(g, 0x9f66, 10000, 0, 0);
            return 0;
        }
        goto ask;
    }
    if (!p || !(c = &p->cars[car])->owned)
        return 0;
    garageCarSellPrice(car, &carSell);
    moneyText((float)carSell, s_scCarSell, sizeof(s_scCarSell));
    for (i = 0; i < c->value[0]; i++) {
        garageBoosterSellPrice(car, i, &part);
        booster += part;
    }
    for (i = 0; i < c->value[1]; i++) {
        garageEngineSellPrice(car, i, &part);
        engine += part;
    }
    for (i = 0; i < c->value[2]; i++) {
        garageEngineSellPrice(car, i, &part);
        tires += part;
    }
    moneyText((float)(tires + engine + booster), s_scPartsSell, sizeof(s_scPartsSell));
    sprintf(s_scQuestion, crsConvertPtr(0x9f61), s_scCarSell, s_scPartsSell);
    garageCarPrice(car, &cheapest);
    for (i = 0; i < 3; i++) {
        if (i == car)
            continue;
        if (p->cars[i].owned)
            goto ask;
        garageCarPrice(i, &price);
        if (price <= cheapest)
            cheapest = price;
    }
    if (modGarageOwnsOther(p, -1))      /* (modern 1.15: an added car / body bought in the garage is a car too) */
        goto ask;
    if (p->points + carSell + tires + engine + booster < cheapest) {
        gmrMessageBox(g, 0x9f66, 10000, 0, 0);
        return 0;
    }
ask:
    gmrMessageBox(g, (UINT_PTR)s_scQuestion, 0x2718, 0x2719, SC_SELL);
    return 1;
}

/* @ 0x4d6190  Buy car answered Yes */
static int scBuy(GMPGROUP *g)
{
    PLAYER *p = plrGetCurrent();
    int look = selectedCar(g);
    if (look > 2)                       /* (modern 1.15: written to <Saves>\ModCars before it counts) */
        return p ? modGarageBuy(p, look) : 0;
    return p ? garageBuyCar(p, look) : 0;
}

/* @ 0x4d6220  Sell car answered Yes */
static int scSell(GMPGROUP *g)
{
    PLAYER *p = plrGetCurrent();
    int look = selectedCar(g);
    if (look > 2)                       /* (modern 1.15) */
        return p ? modGarageSell(p, look) : 0;
    return p ? garageSellCar(p, look) : 0;
}

/* @ 0x4d63a0  Next skin: the paint cycles through the car's skins, saved at once */
static void scNextSkin(GMPGROUP *g)
{
    int car = selectedCar(g), n;
    PLAYER *p = plrGetCurrent();
    PLAYERCAR *c;
    if (car > 2) {                      /* (modern 1.15: an added look cycles its own paints, in its own record; the
                                         * Quick race's Skin row goes back to the profile's paint) */
        if (!p || (n = modLookPaints(car)) <= 0 || !(c = lookRec(p, car))->owned)
            return;
        c->value[3] = (c->value[3] + 1) % n;
        modSkinSelect(-1);
        if (!modGarageSave(p))
            c->value[3] = (c->value[3] + n - 1) % n;
        commSet(g, p, car, 1);
        return;
    }
    if (!p || (n = carPaintCount(car, 0)) <= 0)
        return;
    p->cars[car].value[3] = (p->cars[car].value[3] + 1) % n;
    carSetupPlayer(p, car);
    plrSave(p);
}

/* @ 0x4d5a90  GMP_NOTIFY */
static int scNotify(GMPGROUP *g, GMPADDR *from)
{
    logLevel(5, "Garage: select car 0x%x\n", from ? from->nmb : 0);
    switch (from ? from->nmb : 0) {
    case SC_CAR:
        scUpdate(g);
        break;
    case SC_SKIN:
        scNextSkin(g);
        break;
    case SC_BUY:
        scAskBuy(g);
        break;
    case SC_SELL:
        scAskSell(g);
        break;
    }
    return 1;
}

/* @ 0x4d5430 */
static int selectCarProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    switch (msg) {
    case GMP_TIMER:                     /* the preview's texts white while the car's enum has the focus */
        if (gmpGroupFind(g, GMR_ENM, SC_CAR))
            gmrCarsCommGrey(g, !isFocused(gmpGroupFind(g, GMR_ENM, SC_CAR)));
        gmrDialogLinkColor(g, SC_CAR, SC_PRICE);
        return 1;
    case GMP_INIT_DIALOG:
        if (!scCreate(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        scStore(g);
        scDestroy(g);
        return 1;
    case GMP_NOTIFY:
        return scNotify(g, from);
    case 0x266:                         /* a message box answered */
        if (!param || !*(int *)param)
            return 1;
        logLevel(5, "Garage: select car answer 0x%x\n", *(int *)param);
        if (*(int *)param == SC_BUY)
            scBuy(g);
        else if (*(int *)param == SC_SELL)
            scSell(g);
        else
            return 0;
        plrSave(plrGetCurrent());
        scUpdate(g);
        return 1;
    case 0x270:                         /* the page fades out: its buttons slide out */
        slideOut(g, SC_SKIN);
        slideOut(g, SC_BUY);
        slideOut(g, SC_SELL);
        return 1;
    }
    return 1;
}

/* ================= the upgrade pages (0x4d44e0 booster, 0x4d65d0 engine, 0x4d6ec0 tires) ================= */

enum { UP_BUY = 0x9c4, UP_SELL, UP_SHOT, UP_LEVEL, UP_NAME, UP_INFO, UP_CAR, UP_STATUS, UP_STATUS2 };

static const LAYOUTKEY s_detailKeys[] = {       /* 0x56fad8 */
    {UP_SHOT, GMR_SHS, "shotlistUpgrade"}, {UP_LEVEL, GMR_ENM, "enumUpgrades"}, {UP_NAME, GMR_STT, "staticUpgradeName"},
    {UP_INFO, GMR_STT, "staticUpgradeInfo"}, {UP_CAR, GMR_ENM, "staticCarEnum"},
    {UP_STATUS, GMR_STT, "staticUpgradeStatus"}, {UP_STATUS2, GMR_STT, "staticUpgradeStatus"}, {0, 0, NULL}};

static const float s_upShotUV[4] = {0.109375f, 0.2109375f, 0.88671875f, 0.79296875f};    /* 0x56fac8 */

typedef struct UPKIND {             /* what differs between the three pages */
    int (*info)(int car, int level, char *tex, char *name, char *shortName, char *text);
    int (*price)(int car, int level, int *out);
    int (*sellPrice)(int car, int level, int *out);
    int part;                       /* PLAYERCAR.value[part] */
    UINT_PTR title;                 /* 0x9efc Booster / 0x9efd Engine / 0x9efe Tires */
    const char *sellFmt;            /* booster "%s %s" (0x56c608), the others "\n\n%s %s" (0x56fcc8) */
    int blink;                      /* only the booster's status blinks (0x4d52c8) */
    int flashKind;                  /* 0x14a8bc0: 1 / 2 / 3 */
} UPKIND;

static const UPKIND s_kinds[3] = {
    {boosterInfo, garageBoosterPrice, garageBoosterSellPrice, 0, 0x9efc, "%s %s", 1, 1},   /* 0x4d5050 */
    {engineInfo, garageEnginePrice, garageEngineSellPrice, 1, 0x9efd, "\n\n%s %s", 0, 2},  /* 0x4d6b60 */
    {tiresInfo, garageEnginePrice, garageEngineSellPrice, 2, 0x9efe, "\n\n%s %s", 0, 3}};  /* 0x4d7450 */

/* the part bought blinking on the preview: a copy of the profile with the old part every other 0.2 s, for 5 s */
static int s_flash;                 /* 0x14a63c0 */
static float s_flashTime;           /* 0x14a63c4 */
static PLAYER s_flashPlr;           /* 0x14a63c8 (0x27f8 bytes) */
static int s_flashKind;             /* 0x14a8bc0 */

static char s_upMoney[0x400];       /* 0x57d8c0 */
static char s_upName[0x20];         /* 0x14a60a0 */
static char s_upPrice[0x100];       /* 0x14a60c0 */
static char s_upStatus[0x80];       /* 0x14a61c0 */
static char s_upStatus2[0x80];      /* 0x14a6240 */
static char s_upInfo[0x400];        /* 0x14a62c0 */
static char s_upQuestion[0x400];    /* 0x14a5fa0 */

static int levelIndex(GMPGROUP *g)
{
    return gmrEnumGetIndex(gmpGroupFind(g, GMR_ENM, UP_LEVEL));
}

/* @ 0x4d5050 / 0x4d6b60 / 0x4d7450  the chosen level: its name and description (with its price when it is the
 * next one), "Not available" / "INSTALLED" + its sell price / "sell the previous first", the picture (sliding
 * unless first), Upgrade / Downgrade */
static void upUpdate(GMPGROUP *g, const UPKIND *k, int first)
{
    PLAYER *p = plrGetCurrent();
    GARAGEUPVIEW v;
    int idx, car, price, look = s_look;
    GMPADDR *a;
    if (!p)
        return;
    memset(s_upStatus, 0, sizeof(s_upStatus));
    memset(s_upStatus2, 0, sizeof(s_upStatus2));
    idx = levelIndex(g);
    car = gsGetCar();
    k->info(car, idx + 1, NULL, s_upName, NULL, s_upMoney);
    if (look > 2)                       /* (modern 1.15: an added look's own description of the level, if it has one) */
        modGaragePartText(look, k->part, idx, s_upMoney, 0x400);
    sprintf(s_upInfo, "%s\n%s", s_upName, s_upMoney);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, UP_NAME), k->title);
    garageUpgradeView(lookRec(p, look)->value[k->part], idx, &v);  /* (garageprice.c: the decision, bit-exact tested) */
    if (look > 2 && idx >= modGarageLevels(look, k->part)) {
        /* (modern 1.15: a level the look has not - the PS2 game's limits: "Not available" and why; nothing to do) */
        v.state = -1;
        v.buy = v.sell = 0;
        v.blink = 0.5f;
        strcpy(s_upStatus, crsConvertPtr(0x9f00));
        lstrcpynA(s_upStatus2, modGarageText(0), sizeof(s_upStatus2));
    }
    switch (v.state) {
    case -1:                            /* (modern, above) */
        break;
    case GU_LOCKED:                     /* a level above the next one */
        strcpy(s_upStatus, crsConvertPtr(v.status));
        break;
    case GU_NEXT:                       /* the next one: its price */
        price = 0;
        if (look > 2)                   /* (modern 1.15) */
            modGaragePartPrice(look, k->part, idx, &price);
        else
            k->price(car, idx, &price);
        moneyText((float)price, s_upMoney, 0x400);
        sprintf(s_upPrice, "\n%s: %s", crsConvertPtr(v.priceLine), s_upMoney);
        strcat(s_upInfo, s_upPrice);
        break;
    case GU_INSTALLED:                  /* the installed one */
        strcpy(s_upStatus, crsConvertPtr(v.status));
        if (look > 2)                   /* (modern 1.15) */
            modGaragePartSellPrice(look, k->part, idx, &price);
        else
            k->sellPrice(car, idx, &price);
        moneyText((float)price, s_upMoney, 0x400);
        sprintf(s_upStatus2, k->sellFmt, crsConvertPtr(v.status2), s_upMoney);
        break;
    default:                            /* below the installed one */
        sprintf(s_upStatus2, "%s", crsConvertPtr(v.status2));
    }
    a = gmpGroupFind(g, GMR_STT, UP_STATUS);
    gmrStaticSetText(a, (UINT_PTR)s_upStatus);
    if (k->blink)
        gmrStaticSetBlink(a, v.blink);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, UP_STATUS2), (UINT_PTR)s_upStatus2);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, UP_INFO), (UINT_PTR)s_upInfo);
    gmrShotListSelect(gmpGroupFind(g, GMR_SHS, UP_SHOT), idx, first == 0);
    setSelectableFlag(gmpGroupFind(g, GMR_BTN, UP_BUY), v.buy);
    setSelectableFlag(gmpGroupFind(g, GMR_BTN, UP_SELL), v.sell);
}

/* @ 0x4d53d0  the places from Settings\dlgSETDETAIL */
static int upLayout(GMPGROUP *g)
{
    return layoutTable(g, s_detailKeys, "dlgSETDETAIL");
}

/* @ 0x4d4790  the upgrade pages' widgets */
static int upCreate(GMPGROUP *g)
{
    char name[0x100];
    float r[4], q[4];
    double t;
    GMPADDR *a;
    int i;
    gmrDialogButton(g, 6, 0x271a, UP_BUY, 1, 1, 0);
    slideIn(g, UP_BUY);
    gmrDialogButton(g, 7, 0x274d, UP_SELL, 1, 1, 0);
    slideIn(g, UP_SELL);
    r[0] = kf(0x3ee00000), r[1] = kf(0x3f2fc963), r[2] = kf(0x3f2f0a3e), r[3] = kf(0x3f6f5c29);
    a = member(g, GMR_SHS, UP_SHOT, 6, r);
    gmrShotListSetStrips(a, r, r, 0.0f, 0.0f);
    gmrShotListSetUV(a, s_upShotUV);
    a = member(g, GMR_STT, UP_STATUS, 6, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x10001, 0xffffffffu, 1);
    a = member(g, GMR_STT, UP_STATUS2, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 0x210001, 0xffffffffu, 1);
    q[0] = (float)((double)r[0] - (double)kf(0x3d4ccccd));          /* - 0.05 */
    q[1] = kf(0x3f355555);
    q[2] = (float)((double)r[2] + (double)kf(0x3d4ccccd));          /* + 0.05 */
    q[3] = kf(0x3f400000);
    a = member(g, GMR_ENM, UP_LEVEL, 0x2006, q);
    gmrEnumSetSlide(a, 0);
    gmrEnumSetWrap(a, 0);
    gmrEnumAdd(a, (UINT_PTR)"", 0);
    gmrEnumAdd(a, (UINT_PTR)"", 1);
    gmrEnumAdd(a, (UINT_PTR)"", 2);
    q[0] = kf(0x3e133333), q[1] = kf(0x3f2eeeef), q[2] = kf(0x3ec00000), q[3] = kf(0x3f39999a);
    a = member(g, GMR_STT, UP_NAME, 6, q);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xd0d0d0, 2);
    gmrStaticSetLine(a, 0x400000, -1);
    t = (double)q[3] + (double)kf(0x3c888889);                     /* + 1/60 (fst) */
    q[1] = (float)t;
    q[3] = (float)(t + (double)kf(0x3e555555));                    /* + 0.20833333 */
    a = member(g, GMR_STT, UP_INFO, 6, q);
    gmrStaticSetStyle(a, g_fontSmash20, 0x20001, 0xd0d0d0, 2);
    q[0] = kf(0x3eb9999a), q[1] = kf(0x3e4e81b5), q[2] = kf(0x3f200000), q[3] = kf(0x3e792c60);
    a = member(g, GMR_ENM, UP_CAR, 0x1006, q);
    gmrEnumSetup(a, (UINT_PTR)"", NULL, 0.0f, 1);
    gmrEnumSetSlide(a, 0x40000);
    for (i = 0; i < 3; i++) {
        name[0] = 0;
        carInfo(i, name, NULL, NULL, NULL, NULL);
        gmrEnumAdd(a, (UINT_PTR)name, i);
    }
    gmrEnumSelect(a, gsGetCar(), 0);
    if (s_look > 2) {                   /* (modern 1.15: the added look's name shown) */
        name[0] = 0;
        modLookName(s_look, name, sizeof(name));
        gmrEnumAdd(a, (UINT_PTR)name, s_look);
        gmrEnumSelectValue(a, s_look, 0);
    }
    gmrEnumSetValueWidth(a, kf(0x3f4ccccd));
    upLayout(g);
    commLayout(g);
    commSet(g, plrGetCurrent(), s_look, 1);     /* (gmrCarsCommSet for the game's cars) */
    return 1;
}

/* @ 0x4d4d90 / 0x4d6890 / 0x4d7180  the three levels' pictures, the installed level (at most the third) */
static int upFill(GMPGROUP *g, const UPKIND *k)
{
    char tex[0x20];
    int car = gsGetCar(), i, have;
    GMPADDR *shot = gmpGroupFind(g, GMR_SHS, UP_SHOT);
    PLAYER *p = plrGetCurrent();
    for (i = 0; i < 3; i++) {
        k->info(car, i + 1, tex, NULL, NULL, NULL);
        gmrShotListAdd(shot, NULL, tex, i);
    }
    if (!p)                             /* (the original reads the profile without a check) */
        return 0;
    have = lookRec(p, s_look)->value[k->part];     /* (modern 1.15: p->cars[car] for the game's cars) */
    gmrEnumSelect(gmpGroupFind(g, GMR_ENM, UP_LEVEL), have > 2 ? 2 : have, 0);
    upUpdate(g, k, 1);
    return 1;
}

/* @ 0x4d4b00  the bought part blinking on the preview (every frame of an upgrade page) */
static PLAYERCAR s_flashRec;        /* (modern 1.15: the added look's record blinking) */

/* (modern) an added look's preview with the record, the part of kind `old` (1 .. 3) one level lower */
static void flashLook(int old)
{
    PLAYERCAR c = s_flashRec;
    if (old >= 1 && old <= 3 && c.value[old - 1] > 0)
        c.value[old - 1]--;
    modGaragePreview(s_look, &c);
}

static int upFlash(void)
{
    int car, i = 0, *v;
    if (!s_flash)
        return 1;
    s_flashTime += g_gmp.dt;
    if (s_flashTime > 5.0f) {
        s_flashTime = 5.0f;
        s_flash = 0;
        memset(&s_flashPlr, 0, sizeof(s_flashPlr));
        s_flashKind = 0;
        if (s_look > 2)                 /* (modern 1.15: the look as bought) */
            flashLook(0);
        else
            carSetupPlayer(&s_flashPlr, gsGetCar());
        return 1;
    }
    car = gsGetCar();
    if (0.0f < s_flashTime) {           /* the 0.2 s steps passed: fadd until not below the time */
        double x = 0.0;
        do {
            x += (double)0.2f;
            i++;
        } while (x < (double)s_flashTime);
    }
    if (s_look > 2) {                   /* (modern 1.15: the added look's preview) */
        flashLook(i % 2 ? 0 : s_flashKind);
        return 1;
    }
    if (i % 2) {
        carSetupPlayer(&s_flashPlr, car);
        return 1;
    }
    if (s_flashKind < 1 || s_flashKind > 3)
        return 1;
    v = &s_flashPlr.cars[car].value[s_flashKind - 1];
    (*v)--;                             /* the old part */
    carSetupPlayer(&s_flashPlr, car);
    (*v)++;
    return 1;
}

/* @ 0x4d4c80  the page goes: the blinking stopped, its widgets */
static void upDestroy(GMPGROUP *g)
{
    s_flashTime = 5.0f;
    s_flash = 0;
    memset(&s_flashPlr, 0, sizeof(s_flashPlr));
    s_flashKind = 0;
    if (s_look > 2 && plrGetCurrent())  /* (modern 1.15: the added look as bought) */
        modGaragePreview(s_look, lookRec(plrGetCurrent(), s_look));
    else
        carSetupPlayer(&s_flashPlr, gsGetCar());
    destroyMember(g, GMR_BTN, UP_BUY);
    destroyMember(g, GMR_BTN, UP_SELL);
    destroyMember(g, GMR_SHS, UP_SHOT);
    destroyMember(g, GMR_ENM, UP_LEVEL);
    destroyMember(g, GMR_STT, UP_NAME);
    destroyMember(g, GMR_STT, UP_INFO);
    destroyMember(g, GMR_ENM, UP_CAR);
    destroyMember(g, GMR_STT, UP_STATUS);
    destroyMember(g, GMR_STT, UP_STATUS2);
}

/* @ 0x4d4e40 / 0x4d6940 / 0x4d7230  GMP_NOTIFY: Upgrade / Downgrade asked, another level chosen */
static int upNotify(GMPGROUP *g, const UPKIND *k, GMPADDR *from)
{
    PLAYER *p;
    int idx, car, price, *have;
    logLevel(5, "Garage: upgrade page %i 0x%x\n", k->flashKind, from ? from->nmb : 0);
    switch (from ? from->nmb : 0) {
    case UP_LEVEL:
        upUpdate(g, k, 0);
        return 1;
    case UP_SELL:                       /* the money after selling the installed level */
        p = plrGetCurrent();
        idx = levelIndex(g);
        car = gsGetCar();
        have = &lookRec(p, s_look)->value[k->part];    /* (modern 1.15: p->cars[car] for the game's cars) */
        if (*have != idx + 1)
            gmrMessageBox(g, 0x9f09, 10000, 0, 0);     /* (the original goes on to the question too) */
        price = 0;
        if (s_look > 2)
            modGaragePartSellPrice(s_look, k->part, *have - 1, &price);
        else
            k->sellPrice(car, *have - 1, &price);
        moneyText((float)(p->points + price), s_upMoney, 0x400);
        sprintf(s_upQuestion, crsConvertPtr(0x9f05), s_upMoney);
        gmrMessageBox(g, (UINT_PTR)s_upQuestion, 0x2718, 0x2719, UP_SELL);
        return 1;
    case UP_BUY:                        /* the money left after buying the chosen level */
        p = plrGetCurrent();
        idx = levelIndex(g);
        car = gsGetCar();
        price = 0;
        if (s_look > 2)                 /* (modern 1.15) */
            modGaragePartPrice(s_look, k->part, idx, &price);
        else
            k->price(car, idx, &price);
        if (lookRec(p, s_look)->value[k->part] == idx + 1) {
            gmrMessageBox(g, 0x9f06, 10000, 0, 0);
            return 1;
        }
        if (p->points < price) {
            gmrMessageBox(g, 0x9f08, 10000, 0, 0);
            return 1;
        }
        moneyText((float)(p->points - price), s_upMoney, 0x400);
        sprintf(s_upQuestion, crsConvertPtr(0x9f05), s_upMoney);
        gmrMessageBox(g, (UINT_PTR)s_upQuestion, 0x2718, 0x2719, UP_BUY);
        return 1;
    }
    return 1;
}

/* the answers (0x266 of 0x4d44e0 / 0x4d65d0 / 0x4d6ec0): Downgrade sells the installed level, Upgrade buys the
 * chosen one (the next level, value + 1) and starts the blinking */
static void upAnswer(GMPGROUP *g, const UPKIND *k, int id)
{
    PLAYER *p;
    int car;
    logLevel(5, "Garage: upgrade page %i answer 0x%x\n", k->flashKind, id);
    if (id == UP_SELL) {
        car = gsGetCar();
        p = plrGetCurrent();
        if (s_look > 2) {               /* (modern 1.15: the added look's record, written before it counts) */
            if (!p || !modGarageUpgradeSell(p, s_look, k->part))
                return;
        } else
            garageUpgradeSell(p, car, k->part);     /* (garageprice.c, bit-exact tested) */
        upUpdate(g, k, 0);
        gmpGroupSetFocus(g, gmpGroupFind(g, GMR_BTN, UP_BUY));
        commSet(g, p, s_look, 1);       /* (gmrCarsCommSet for the game's cars) */
        gmrPlayerCardSet(g, p, 0);
        plrSave(p);
    } else if (id == UP_BUY) {
        p = plrGetCurrent();
        car = gsGetCar();
        if (s_look > 2) {               /* (modern 1.15) */
            if (!p || !modGarageUpgradeBuy(p, s_look, k->part, levelIndex(g)))
                return;
        } else if (!garageUpgradeBuy(p, car, k->part, levelIndex(g)))     /* (garageprice.c, bit-exact tested) */
            return;
        plrSave(p);
        commSet(g, p, s_look, 1);
        gmrPlayerCardSet(g, p, 0);
        upUpdate(g, k, 0);
        gmpGroupSetFocus(g, gmpGroupFind(g, GMR_BTN, UP_SELL));
        s_flashTime = 0.0f;
        s_flash = 1;
        s_flashPlr = *p;
        s_flashRec = *lookRec(p, s_look);
        s_flashKind = k->flashKind;
    }
}

/* @ 0x4d44e0 / 0x4d65d0 / 0x4d6ec0 */
static int upgradeProc(const UPKIND *k, int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    switch (msg) {
    case GMP_TIMER:
        upFlash();
        gmrDialogLinkColor(g, UP_LEVEL, UP_NAME);
        gmrDialogLinkColor(g, UP_LEVEL, UP_INFO);
        return 1;
    case GMP_INIT_DIALOG:
        if (!upCreate(g))
            return 0;
        upFill(g, k);
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        upDestroy(g);
        return 1;
    case GMP_NOTIFY:
        return upNotify(g, k, from);
    case 0x266:
        if (param)
            upAnswer(g, k, *(int *)param);
        return 1;
    case 0x270:
        slideOut(g, UP_BUY);
        slideOut(g, UP_SELL);
        return 1;
    }
    return 1;
}

/* ================= the screen (0x4c6000) ================= */

#define GR_FIRST 0x7d3
#define GR_LAST 0x7d6

static int s_tab;                   /* 0x14a48ec */

/* the page table 0x56cf08 + id * 4 */
static int pageProc(int page, int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    switch (page) {
    case 0x7d3:
        return selectCarProc(msg, from, param, g, self);
    case 0x7d4:
        return upgradeProc(&s_kinds[0], msg, from, param, g, self);
    case 0x7d5:
        return upgradeProc(&s_kinds[1], msg, from, param, g, self);
    case 0x7d6:
        return upgradeProc(&s_kinds[2], msg, from, param, g, self);
    }
    return 1;
}

/* @ 0x4c61d0  GMP_NOTIFY: both header buttons leave, a tab swaps the page */
static int garageNotify(GMPGROUP *g, GMPADDR *from)
{
    int id = from ? from->nmb : 0;
    logLevel(5, "Garage: 0x%x (page 0x%x)\n", id, s_tab);
    switch (id) {
    case 0x7d1:
    case 0x7d2:
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
        return 1;
    case 0x7d3:
    case 0x7d4:
    case 0x7d5:
    case 0x7d6:
        if (id > 0 && id != s_tab && s_tab >= GR_FIRST && s_tab <= GR_LAST)
            gmrDialogTimer(g, 0.5f, 0x270, NULL, 0x271, (void *)(INT_PTR)id);
        return 1;
    }
    return 1;
}

static GMPGROUP *s_testGroup;       /* (rebuild only: the open garage, for menuGarageTestLog) */

static const char *flagText(GMPGROUP *g, unsigned cls, int id)
{
    GMPADDR *a = g ? gmpGroupFind(g, cls, id) : NULL;
    if (!a)
        return "-";
    return (a->flags & GMPA_SELECTABLE) ? "on" : "off";
}

/* rebuild only, a test aid (the developer console's `garage`, menutest.c): the open garage's state into the log - the
 * page, the profile's cash and cars, the buttons' selectable flags and the page's status texts */
void menuGarageTestLog(void)
{
    GMPGROUP *g = s_testGroup;
    PLAYER *p = plrGetCurrent();
    int i;
    if (!g || !p) {
        logMsg("menutest: garage: not open");
        return;
    }
    logMsg("menutest: garage: page 0x%x, car %i, cash %i, score %i, %s, focus 0x%x", s_tab, gsGetCar(), p->points,
           p->score, gmpGroupIsBusy(g) ? "BUSY" : "not busy",
           gmpGroupGetFocus(g, NULL, NULL) ? gmpGroupGetFocus(g, NULL, NULL)->nmb : 0);
    for (i = 0; i < 3; i++)
        logMsg("menutest: garage: car %i owned %i booster %i engine %i tires %i paint %i", i, p->cars[i].owned,
               p->cars[i].value[0], p->cars[i].value[1], p->cars[i].value[2], p->cars[i].value[3]);
    if (s_look > 2) {                   /* (modern 1.15: the shown added look) */
        char nm[64];
        PLAYERCAR *c = lookRec(p, s_look);
        int price = -1;
        modLookName(s_look, nm, sizeof(nm));
        modGarageCarPrice(s_look, &price);
        logMsg("menutest: garage: look %i \"%s\" (sold %i, price %i, levels %i %i %i) owned %i booster %i engine %i "
               "tires %i paint %i", s_look, nm, modGarageSold(s_look), price, modGarageLevels(s_look, 0),
               modGarageLevels(s_look, 1), modGarageLevels(s_look, 2), c->owned, c->value[0], c->value[1],
               c->value[2], c->value[3]);
    }
    logMsg("menutest: garage: tabs %s %s %s %s, header %s / back %s", flagText(g, GMR_BTN, 0x7d3),
           flagText(g, GMR_BTN, 0x7d4), flagText(g, GMR_BTN, 0x7d5), flagText(g, GMR_BTN, 0x7d6),
           flagText(g, GMR_BTN, 0x7d1), flagText(g, GMR_BTN, 0x7d2));
    if (s_tab == GR_FIRST)
        logMsg("menutest: garage: select car: shown %i, Next skin %s, Buy car %s, Sell car %s, price \"%s\"",
               gmpGroupFind(g, GMR_ENM, SC_CAR) ? selectedCar(g) : -1, flagText(g, GMR_BTN, SC_SKIN),
               flagText(g, GMR_BTN, SC_BUY), flagText(g, GMR_BTN, SC_SELL), s_scPrice);
    else
        logMsg("menutest: garage: upgrade page: level index %i, Upgrade %s, Downgrade %s, status \"%s\" / \"%s\"",
               gmpGroupFind(g, GMR_ENM, UP_LEVEL) ? levelIndex(g) : -1, flagText(g, GMR_BTN, UP_BUY),
               flagText(g, GMR_BTN, UP_SELL), s_upStatus, s_upStatus2);
}

/* @ 0x4c6000 */
int menuGarageProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    GMPADDR *a;
    if (msg == 0x6f && getenv("RCCARSRE_GARAGEDBG")) {
        /* rebuild only, a test aid (default off): RCCARSRE_GARAGEDBG=1 logs every change of the focused widget, so
         * key scripts (tools\keytest.ps1) can be checked against the log */
        static int last = -1;
        GMPADDR *f = gmpGroupGetFocus(g, NULL, NULL);
        int nmb = f ? f->nmb : 0;
        if (nmb != last)
            logLevel(5, "Garage: focus 0x%x busy %i\n", nmb, gmpGroupIsBusy(g));
        last = nmb;
    }
    switch (msg) {
    case GMP_INIT_DIALOG:
        s_look = startLook();           /* (modern 1.15: the game system's car, or the chosen added look it sells) */
        logLevel(5, "Garage: open (look %i)\n", s_look);
        s_testGroup = g;
        gmrDialogHeader(g, 0x2744, 0x7d0, 0, 0x7d1, 0x2713, 0x7d2);
        a = gmrDialogHeaderButton(g);
        if (a && a->magic == GMP_MAGIC)
            a->flags |= GMPA_SELECTABLE;
        gmrDialogButton(g, 0, 0x274b, 0x7d3, 1, 0, 1);
        gmrDialogButton(g, 1, 0x2749, 0x7d4, 1, 0, 1);
        gmrDialogButton(g, 2, 0x274a, 0x7d5, 1, 0, 1);
        gmrDialogButton(g, 3, 0x2748, 0x7d6, 1, 0, 1);
        s_tab = GR_FIRST;
        gmrDialogSelectTab(g, 0);
        gmrCarsCommCreate(g, plrGetCurrent(), gsGetCar(), 0x7d0);
        if (s_look > 2)                 /* (modern 1.15) */
            commSet(g, plrGetCurrent(), s_look, 1);
        break;
    case GMP_TERM_DIALOG:
        gmrCarsCommDestroy(g);
        s_testGroup = NULL;
        break;
    case GMP_NOTIFY:
        if (!garageNotify(g, from))
            return 0;
        break;
    case 0x26b:
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    case 0x271:                         /* the page faded out: the next one */
        pageProc(s_tab, GMP_TERM_DIALOG, NULL, NULL, g, self);
        s_tab = (int)(INT_PTR)param;
        pageProc(s_tab, GMP_INIT_DIALOG, NULL, NULL, g, self);
        gmrDialogSelectTab(g, s_tab - GR_FIRST);
        break;
    }
    if (s_tab >= GR_FIRST && s_tab <= GR_LAST)
        pageProc(s_tab, msg, from, param, g, self);
    return 1;
}
