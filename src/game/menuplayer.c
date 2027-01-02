/* The player screen ("Change player", handler 0x4d1d10 under the dialog procedure 0x4de310): the table of the
 * players (0x5dd: name, score, money, play time; sorted by 0x4d2210), the card of the selected player (0x4a7030),
 * the face choice (`&ENM` 0x5dc over the system faces, active for the player just made or the one chosen with
 * "Change face"), the buttons New (0x5e3: the name dialog 0x4d2a10), Delete (0x5e4, after a Yes / No box), the
 * sort (0x5e5: name, score, money, time in turn) and Change face (0x5e6); the title and back buttons (0x5e1 /
 * 0x5e2) make the selected player the current one (config Player / Name) and leave. The screen does not go
 * without a current player (0x26b). The main menu pushes it when config Player / Name names no player (0x4c97d8)
 * and from its "Change player" button (0x646).
 *
 * Saves: the players' files are read and written in the rebuild's own folder (Saves\Players, saves.c); deleting
 * one deletes its file there; config Player / Name goes into Saves\RCCars.crs at the exit (cfg.c, 0x403f40).
 * The table's scroll bar `&VSB` 0x5de: src\game\gmrvsb.c. */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "gminput.h"
#include "racelogic.h"
#include "gamefont.h"
#include "gameinfo.h"
#include "gmr.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "players.h"
#include "faces.h"
#include "saves.h"
#include "luamod.h"

static PLAYER *s_edit;              /* 0x14a5c30 the player whose face the enum changes */
static unsigned s_sort;             /* 0x14a5c34 the sort: 1 name, 2 score, 4 money, 8 time; 0x10 reversed */
static GMPGROUP *s_screen;          /* 0x14a5c58 */
static char s_time[0x20];           /* 0x14a5c38 */

static const float s_tableRect[4] = {0.10625f, 0.38833332f, 0.64375f, 0.85333335f};   /* 0x56f8c8 */
static const float s_rowHeight = 0.105f;                                              /* 0x56f8d8 */

/* @ 0x4d2210  the players' order: by name, score, money or play time; 0x10 reverses it */
static int compare(void *va, void *vb, int mode)
{
    const PLAYER *a = (const PLAYER *)va, *b = (const PLAYER *)vb;
    int r;
    if (!a || !b)
        return 0;
    switch (mode & 0xf) {
    case 1:
        r = -_stricmp(a->name, b->name);
        break;
    case 2:
        r = a->score < b->score ? -1 : a->score > b->score;
        break;
    case 4:
        r = a->points < b->points ? -1 : a->points > b->points;
        break;
    case 8:
        r = a->time < b->time ? -1 : b->time < a->time ? 1 : 0;
        break;
    default:
        r = 0;
    }
    return (mode & 0x10) ? -r : r;
}

static GMPADDR *table(GMPGROUP *g)
{
    return gmpGroupFind(g, GMR_TBL, 0x5dd);
}

/* @ 0x4d28c0  the table's rows from the players; the current player selected (else the first row); sorted */
static int fill(GMPGROUP *g)
{
    GMPADDR *t;
    PLAYER *p;
    int i;
    if (!g || !(t = table(g)))
        return 0;
    gmrTableClear(t);
    for (i = 0; (p = plrGet(i)) != NULL; i++) {
        gmrTableAddRow(t, s_rowHeight, p);
        /* the name is the cell's format in the original (0x4bc6d0(.., player)); "%s" here, so a '%' in a name
         * cannot read arguments that are not there */
        gmrTableSetCell(t, i, 0, g_fontSmash20, 0x200001, 0xffffffffu, 0x400000, (UINT_PTR)"%s", p->name);
        gmrTableSetCell(t, i, 1, g_fontSmash20, 0x210001, 0xffffffffu, 0, (UINT_PTR)"%i", p->score);
        gmrTableSetCell(t, i, 2, g_fontSmash20, 0x210001, 0xffffffffu, 0, (UINT_PTR)"%i", p->points);
        gmrTableSetCell(t, i, 3, g_fontSmash20, 0x210001, 0xffffffffu, 0, (UINT_PTR)timeFormat(p->time, s_time, 2));
        if (p == plrGetCurrent())
            gmrTableSelect(t, i);
    }
    if (gmrTableGetSelected(t) == -1)
        gmrTableSelect(t, 0);
    gmrTableSort(t, compare, (int)s_sort);
    return 1;
}

/* @ 0x4d2810  the enum's face for the player being changed: its picture replaced, the card, the file */
static void applyFace(GMPGROUP *g)
{
    char name[0x104];
    PLAYER *p = (PLAYER *)gmrTableGetSelectedData(table(g));
    if (!p || p != s_edit)
        return;
    if (p->face)
        csiDestroyImage(p->face);
    p->face = faceCopy(gmrEnumGetIndex(gmpGroupFind(g, GMR_ENM, 0x5dc)), name);
    if (!p->face)
        p->face = plrDefaultFace();
    gmrPlayerCardSet(g, p, 0);
    plrSaveFile(NULL, p);
}

/* @ 0x4d26f0  the selected player: its last choices to the game system, the card, the buttons that need one;
 * the face enum on for the player being changed */
static void update(GMPGROUP *g)
{
    PLAYER *p = (PLAYER *)gmrTableGetSelectedData(table(g));
    GMPADDR *e;
    if (!p) {
        gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, 0x5e2), 0);
        gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, 0x5e4), 0);
    } else {
        gsSetCar(p->car);
        gsSetTrack(p->track);
        gsSetLaps(p->laps);
        gsSetValue(p->value27e0);
        gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, 0x5e2), 1);
        gmpGroupSetSelectable(g, gmpGroupFind(g, GMR_BTN, 0x5e4), 1);
        gmrPlayerCardSet(g, p, 0);
    }
    e = gmpGroupFind(g, GMR_ENM, 0x5dc);
    if (s_edit && p == s_edit) {
        gmpGroupSetSelectable(g, e, 1);
        applyFace(g);
        return;
    }
    gmpGroupSetSelectable(g, e, 0);
}

/* @ 0x4d22f0  the table, its header ("Player", score, money, time), the card of the current player, the face enum */
static void create(GMPGROUP *g)
{
    static const float widths[4] = {0.3f, 0.2f, 0.3f, 0.2f};
    static const float enumRect[4] = {0.0875f, 0.33333334f, 0.32625f, 0.35f};
    GMPADDR *t, *e;
    int i;
    t = gmpGroupCreateMember(g, GMR_TBL, 0x5dd, 0x2006);
    gmpSetRect(t, s_tableRect);
    gmrTableSetup(t, NULL, 4, widths, 0x500000, 1);
    gmrTableSetHeader(t, 0.12f, 0);
    gmrTableSetHeadCell(t, 0, g_fontSmash26, 0x100001, 0xffffffffu, 0, 41000);
    gmrTableSetHeadCell(t, 1, g_fontSmash26, 0x110001, 0xffffffffu, 0, 0xa029);
    gmrTableSetHeadCell(t, 2, g_fontSmash26, 0x110001, 0xffffffffu, 0, 0xa02a);
    gmrTableSetHeadCell(t, 3, g_fontSmash26, 0x110001, 0xffffffffu, 0, 0xa02b);
    fill(g);
    gmrTableAddScrollBar(t, 0x5de, 0.04f);
    gmrPlayerCardCreate(g);                     /* 0x4a7030(g, current, 0) */
    gmrPlayerCardSet(g, plrGetCurrent(), 0);
    e = gmpGroupCreateMember(g, GMR_ENM, 0x5dc, 0x2002);
    gmpSetRect(e, enumRect);
    gmrEnumSetup(e, (UINT_PTR)"", NULL, 0.0f, 1);   /* (0x584e4c, an empty string) */
    gmrEnumSetSlide(e, 0);
    for (i = 0; i < faceCount(); i++)
        gmrEnumAdd(e, (UINT_PTR)"", 0);
    gmrPlayerCardLayout(g);                     /* 0x4a7670 */
    update(g);
}

/* @ 0x4d24a0 */
static void destroy(GMPGROUP *g)
{
    gmpDestroyAddressPtr(table(g));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMP_FOURCC('&', 'V', 'S', 'B'), 0x5de));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_ENM, 0x5dc));
    gmrPlayerCardDestroy(g);
}

/* @ 0x4d2500  the buttons, the table's and the enum's choices */
static void action(GMPGROUP *g, GMPADDR *from)
{
    GMPADDR *t;
    PLAYER *p;
    int one = 1;
    switch (from ? from->nmb : 0) {
    case 0x5dc:                                 /* another face */
        applyFace(g);
        break;
    case 0x5dd:                                 /* another row */
        update(g);
        return;
    case 0x5e1:                                 /* the title or back button: this player plays */
    case 0x5e2:
        if ((p = (PLAYER *)gmrTableGetSelectedData(table(g))) != NULL) {
            plrSetCurrent(p);
            cfgSetStr("Player", "Name", p->name);       /* (into Saves\RCCars.crs at the exit) */
            gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
            return;
        }
        break;
    case 0x5e3:                                 /* New: the name dialog */
        gmpPushScreen(menuNewPlayerProc, NULL, 0);
        return;
    case 0x5e4:                                 /* Delete: never the last player; Yes / No first */
        t = table(g);
        if (gmrTableGetSelected(t) > -1) {
            if (gmrTableRowCount(t) < 2) {
                gmrMessageBox(g, 0xa02d, 10000, 0, 0);
                return;
            }
            if (gmrTableGetSelected(t) > -1) {
                gmrMessageBox(g, 0xa031, 0x2718, 0x2719, 0x5e4);
                return;
            }
        }
        gmrMessageBox(g, 0xa02e, 10000, 0, 0);
        return;
    case 0x5e5:                                 /* the sort button slides out, 0x272 re-sorts */
        gmpSendMsg(from, 0x268, &one, NULL);
        gmrDialogTimer(g, 0.5f, 0, NULL, 0x272, NULL);
        return;
    case 0x5e6:                                 /* Change face: the selected player's face may change */
        if ((p = (PLAYER *)gmrTableGetSelectedData(table(g))) != NULL) {
            s_edit = p;
            update(g);
            return;
        }
        break;
    }
}

/* @ 0x4d1d10 */
int menuPlayerProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    GMPADDR *a;
    PLAYER *p;
    int sel, one = 1;
    char text[0x100];
    (void)self;
    switch (msg) {
    case GMP_INIT_DIALOG:
        gmrDialogHeader(g, 0x2726, 0x5e0, 0, 0x5e1, 0x2715, 0x5e2);
        if (!plrGetCurrent()) {
            crsGetString(NULL, 0x9e3b, text, sizeof(text));
            s_edit = plrFind(text);             /* the first player made at the start: its face may change */
        } else {
            s_edit = NULL;
        }
        if ((a = gmrDialogHeaderButton(g)) != NULL)
            a->flags |= GMPA_SELECTABLE;
        gmrDialogButton(g, 0, 0x2727, 0x5e3, 1, 0, 0);
        gmrDialogButton(g, 1, 0x2728, 0x5e4, 1, 0, 0);
        gmrDialogButton(g, 6, 0x2729, 0x5e5, 1, 1, 0);
        gmrDialogButton(g, 7, 0x2757, 0x5e6, 1, 1, 0);
        s_sort = 0x11;
        create(g);
        s_screen = g;
        return 1;
    case GMP_TERM_DIALOG:
        s_screen = NULL;
        destroy(g);
        return 1;
    case 0x7a:                                  /* a double click on the table's row: as the back button */
        action(g, gmrDialogSlotButton(g, -101));
        return 1;
    case GMP_NOTIFY:
        action(g, from);
        return 1;
    case 0x266:                                 /* the Yes of Delete */
        if (param && *(const int *)param == 0x5e4) {
            a = table(g);
            sel = gmrTableGetSelected(a);
            if (sel < 0 || gmrTableRowCount(a) < 2) {
                gmrMessageBox(g, 0xa02d, 10000, 0, 0);
                return 1;
            }
            p = (PLAYER *)gmrTableGetSelectedData(a);
            if (plrGetCurrent() == p)
                plrSetCurrent(NULL);
            if (s_edit == p)
                s_edit = NULL;
            if (p && plrDelete(p->name)) {
                gmrTableRemoveRow(a, sel);
                fill(g);
                update(g);
                return 1;
            }
            gmrMessageBox(g, 0xa02c, 10000, 0, 0);
        }
        return 1;
    case 0x26b:                                 /* after sliding out: only with a current player */
        if (!plrGetCurrent())
            return 1;
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    case 0x272: {                               /* the next sort, the button's text, slid in again */
        unsigned k = (s_sort & 0xf) << 1;
        UINT_PTR t = 0;
        if (!(k & 0xf))
            k = 1;
        s_sort = (s_sort & ~0xfu) | k;
        gmrTableSort(table(g), compare, (int)s_sort);
        a = gmpGroupFind(g, GMR_BTN, 0x5e5);
        switch (s_sort & 0xf) {
        case 1: t = 0x2729; break;
        case 2: t = 0x272a; break;
        case 4: t = 0x272b; break;
        case 8: t = 0x272c; break;
        }
        if (t)
            gmrButtonSetText(a, t);
        gmpSendMsg(a, 0x267, &one, NULL);
        return 1;
    }
    case 0x278:                                 /* a new player's name from the dialog */
        if (plrFind((const char *)param)) {
            gmrMessageBox(g, 0xa02f, 10000, 0, 0);
            return 1;
        }
        gsSetCar(0);
        gsSetTrack(0);
        gsSetLaps(5);
        gsSetValue(0);
        if (!(p = plrCreate((const char *)param, NULL))) {
            gmrMessageBox(g, 0xa030, 10000, 0, 0);
            return 1;
        }
        if (plrSaveFile(NULL, p)) {
            s_edit = p;
            plrSetCurrent(p);
            fill(g);
            update(g);
            gmrEnumSelect(gmpGroupFind(g, GMR_ENM, 0x5dc), 0, 0);
            applyFace(g);
            logLevel(2, "players: new player %s (%s)\n", p->name, p->path);
            luaEvProfile("created", p->name);
            return 1;
        }
        gmrMessageBox(g, 0x2a84, 10000, 0, 0);
        return 1;
    }
    return 1;
}

/* ---- the name dialog (0x4d2a10, its own screen over the player screen) ---- */

/* @ 0x4d2a10  the edit field "Name:" (0x5df, at most 10 characters, none of \ / * & ? |), OK (0x5e7) and Cancel
 * (0x5e8) in the message box frame; Enter / OK / the field's Enter fade it out and send the name (0x278) to the
 * player screen, Esc / Cancel fade it out */
int menuNewPlayerProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static const float frame[4] = {0.25f, 0.4f, 0.75f, 0.62f};
    static const float full[4] = {0.0f, 0.0f, 1.0f, 1.0f};                 /* 0x564830 */
    GMPGROUP *g = (GMPGROUP *)user;
    char title[0x100], name[0x10];
    float r[4];
    GMPADDR *a;
    switch (msg) {
    case GMP_RENDER: {                          /* the screen dimmed, the frame, then the widgets (0x265) */
        float t = (float)(gmpGetColor(self) >> 24);
        unsigned c = gmpGetColor(self);
        if (t < 0.0f)
            t = 0.0f;
        else if (!(t <= 175.0f))
            t = 255.0f;
        else
            t = t * 1.4571428f;
        r2dRect(full, c, 4);
        gmrPanelFrame(frame, 0, (unsigned)(int)t << 24 | 0xffffffu, 4);
        gmpGroupBroadcast(g, 0x265, NULL, 0, self);
        break;
    }
    case GMP_INIT_DIALOG:
        a = gmpGroupCreateMember(g, GMR_EDT, 0x5df, 0x2006);
        r[0] = 0.32f, r[1] = 0.44f, r[2] = 0.68f, r[3] = 0.47666666f;
        gmpSetRect(a, r);
        sprintf(title, "%s:", crsConvertPtr(0xa032));
        gmrEditSetup(a, title, NULL, 0.46874997f, 1, 0);
        gmrEditSetMax(a, 10);
        gmrEditSetForbidden(a, "\\/*&?|");
        gmrEditSetSlide(a, 0);
        a = gmpGroupCreateMember(g, GMR_MBB, 0x5e7, 0x2006);
        r[0] = 0.32f, r[1] = 0.52f, r[2] = 0.48875f, r[3] = 0.58f;
        gmpSetRect(a, r);
        gmrMsgButtonSet(a, 0x2710, 1);
        a = gmpGroupCreateMember(g, GMR_MBB, 0x5e8, 0x2006);
        r[0] = 1.0f - 0.48875f, r[2] = r[0] + 0.16875f;
        gmpSetRect(a, r);
        gmrMsgButtonSet(a, 0x2711, 0);
        gmpSetColor(self, 0x20);
        gmpAnimColor(self, 3, 0, 0xaf, 0.5f, 0, 1);
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        break;
    case 0x8c: {                                /* Esc cancels, Enter takes the name */
        const INPUTMAP *m = (const INPUTMAP *)param;
        if (m && inpFired(m, INP_ESC)) {
            gmpAnimColor(self, 3, 0xaf, 0, 0.5f, 0x277, 1);
            gmpGroupBroadcast(g, 0x270, NULL, 0, self);
        } else if (m && inpFired(m, INP_ENTER)) {
            gmpAnimColor(self, 3, 0xaf, 0, 0.5f, 0x276, 1);
            gmpGroupBroadcast(g, 0x270, NULL, 0, self);
        }
        break;
    }
    case GMP_NOTIFY:
        if (!from)
            break;
        if (from->nmb == 0x5e7 || from->nmb == 0x5df) {
            gmpAnimColor(self, 3, 0xaf, 0, 0.5f, 0x276, 1);
            gmpGroupBroadcast(g, 0x270, NULL, 0, self);
        } else if (from->nmb == 0x5e8) {
            gmpAnimColor(self, 3, 0xaf, 0, 0.5f, 0x277, 1);
            gmpGroupBroadcast(g, 0x270, NULL, 0, self);
        }
        break;
    case 0x277:                                 /* faded out: Cancel */
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    case 0x276:                                 /* faded out: the name to the player screen */
        memset(name, 0, sizeof(name));
        gmrEditGetText(gmpGroupFind(g, GMR_EDT, 0x5df), name, sizeof(name));
        gmpPopScreen(g, 1, 1, 1);
        if (name[0] && s_screen)
            gmpGroupSendMsg(s_screen, 0x278, name, NULL);
        return 0;
    }
    return gmrEngineDialogProc(msg, from, param, g, self);
}
