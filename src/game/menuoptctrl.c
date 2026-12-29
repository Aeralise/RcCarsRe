/* The Options screen's "Customize controls" page (handler 0x4c2f70): "Show controls for" (`&ENM` 0x17d4, Player 1 /
 * Player 2), the layout (`&ENM` 0x17d5: Custom 0x2847 = 5, Keyboard1 0x2848 = 0, Keyboard2 0x2849 = 1 and, when the
 * player has a joystick (Input/KbdJoy? and Joy?Name), Joystick 0x284a = 2, Gamepad 0x284b = 3, Wheel 0x284c = 4:
 * Input/Player1Layout / Player2Layout), a frame (`&STT` 0x2847, "rectLines") and under it a `&HKY` row of two
 * bindings for each of the race's actions (table 0x56ebe0: Gear 4, Reverse 5, Turn Left 2, Turn Right 3, Boost 1,
 * Jump 6, Stop 7, Reset 8), and the explanation (`&STT` 0x17d6): a binding that conflicts with the other player's.
 * Places from Settings\dlgCONTROL_PLAYER (table 0x56ec30); the rows' places are computed (0x4c3030).
 *
 * The rows show the chosen layout's map (the race's layouts and the players' own maps of src\core\gminput.c); a
 * changed binding makes the layout Custom: the rows go into the player's own map (0x14ab5a8 / 0x14ab5ac), which
 * the shutdown writes into RCCars.crs Player1 / Player2 (0x4e4780, Saves\RCCars.crs in the rebuild); a binding the
 * new one shares a key with is cleared. Changing the player writes the rows into the player's race map (0x14ab5c8 /
 * 0x14ab5cc). While a key is captured only the keyboard and the player's joystick are on (0x4c3e50); the page's end
 * switches every device on again (0x4e5070(1)). */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "gamefont.h"
#include "gminput.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "modern.h"

static const struct {
    int id, action;
} s_rows[] = {                                          /* 0x56ebe0: the frame, then the rows (0x56ebe8) */
    {0x2847, 0}, {0x283c, 4}, {0x283d, 5}, {0x283e, 2}, {0x283f, 3}, {0x2840, 1}, {0x2842, 6}, {0x2841, 7},
    {0x2843, 8}};
#define NROWS ((int)(sizeof(s_rows) / sizeof(s_rows[0])))

static const struct {
    int id;
    unsigned cls;
    const char *key;
    unsigned text;
} s_parts[] = {                                         /* 0x56ec30 */
    {0x17d4, GMR_ENM, "enumShowFor", 0xaab4}, {0x17d5, GMR_ENM, "enumLayout", 0xaab5},
    {0x17d6, GMR_STT, "staticExplain", 0}};
#define NPARTS ((int)(sizeof(s_parts) / sizeof(s_parts[0])))

static int s_player;                                    /* 0x149f4ec the player shown */

static GMPADDR *find(GMPGROUP *g, unsigned cls, int id)
{
    return gmpGroupFind(g, cls, id);
}

static int cfgIntDef(const char *name, int def)
{
    int v = def;
    if (!cfgGetInt("Input", name, &v))
        v = def;
    return v;
}

/* the player's control type and joystick name (Input/KbdJoy?, Joy?Name; the defaults 0x4e3280 registers) */
static int playerJoy(char *name, int size)
{
    int kbdJoy = cfgIntDef(s_player ? "KbdJoy2" : "KbdJoy1", 1);
    name[0] = 0;
    cfgGetStr("Input", s_player ? "Joy2Name" : "Joy1Name", name, size);
    return kbdJoy;
}

static const char *layoutKey(void)
{
    return s_player ? "Player2Layout" : "Player1Layout";
}

/* @ 0x4c39c0  a map into the rows (bindings 0 and 1 of each action); a joystick binding takes the player's joystick */
static void rowsFromMap(GMPGROUP *g, INPUTMAP *m)
{
    char name[0x100];
    INPDEV *dev = NULL;
    int i, c;
    if (playerJoy(name, sizeof(name)) && name[0])
        for (i = 0; i < inpDevCount(); i++) {
            INPDEV *d = inpDevGet(i);
            if (d->type == INPDEV_JOYSTICK && !_stricmp(d->name, name)) {
                dev = d;
                break;
            }
        }
    for (i = 1; i < NROWS; i++) {
        GMPADDR *w = find(g, 0, s_rows[i].id);
        for (c = 0; c < 2; c++) {
            INPBIND *b = inpMapBind(m, s_rows[i].action, c);
            if (dev && b && b->type == INPDEV_JOYSTICK)
                inpBindSetDev(b, dev);
            gmrHotKeySet(w, c, b);
        }
    }
}

/* @ 0x4c3b70  the rows into a map (each action's bindings replaced) */
static void rowsToMap(GMPGROUP *g, INPUTMAP *m)
{
    int i, c;
    for (i = 1; i < NROWS; i++) {
        GMPADDR *w;
        inpMapClearAction(m, s_rows[i].action);
        w = find(g, 0, s_rows[i].id);
        for (c = 0; c < 2; c++) {
            INPBIND b;
            if (gmrHotKeyGet(w, c, &b))
                inpMapAdd(m, s_rows[i].action, &b);
        }
    }
}

/* @ 0x4c38d0  the layout chosen: Input/Player?Layout, its map into the rows */
static void layoutChosen(GMPGROUP *g)
{
    GMPADDR *e = find(g, GMR_ENM, 0x17d5);
    int v = gmrEnumGetValue(e, gmrEnumGetIndex(e));
    INPUTMAP *m;
    if (v >= 0 && v <= 4)
        m = inpLayoutMap(v);
    else if (v == 5)
        m = inpOwnMap(s_player);
    else
        return;
    cfgSetInt("Input", layoutKey(), v);
    if (m)
        rowsFromMap(g, m);
}

/* @ 0x4c36c0  the player chosen: the rows into the last player's race map, the new one's into the rows, the layouts
 * the player has (the joystick ones with a joystick) and its layout */
static void playerChosen(GMPGROUP *g)
{
    char name[0x100];
    GMPADDR *e;
    int p = gmrEnumGetIndex(find(g, GMR_ENM, 0x17d4)) != 0, kbdJoy, layout, i;
    if (s_player != p)
        rowsToMap(g, inpRaceMap(s_player));
    s_player = p;
    rowsFromMap(g, inpRaceMap(p));
    kbdJoy = playerJoy(name, sizeof(name));
    e = find(g, GMR_ENM, 0x17d5);
    gmrEnumClear(e);
    gmrEnumAdd(e, 0x2847, 5);
    gmrEnumAdd(e, 0x2848, 0);
    gmrEnumAdd(e, 0x2849, 1);
    if (kbdJoy && name[0]) {
        gmrEnumAdd(e, 0x284a, 2);
        gmrEnumAdd(e, 0x284b, 3);
        gmrEnumAdd(e, 0x284c, 4);
    }
    e = find(g, GMR_ENM, 0x17d5);
    layout = cfgIntDef(layoutKey(), s_player);
    gmrEnumSelect(e, 0, 0);
    for (i = 0; i < gmrEnumCount(e); i++)
        if (gmrEnumGetValue(e, i) == layout) {
            gmrEnumSelect(e, i, 0);
            break;
        }
    layoutChosen(g);
}

/* @ 0x4c33f0  GMP_NOTIFY: the player, the layout, or a changed row: Custom, the bindings that share a key with the
 * new one cleared, the rows into the player's own map */
static void notify(GMPGROUP *g, GMPADDR *from)
{
    int id = from ? from->nmb : 0, i, c, col;
    GMPADDR *e;
    INPBIND fb;
    if (id == 0x17d4) {
        playerChosen(g);
        return;
    }
    if (id == 0x17d5) {
        layoutChosen(g);
        return;
    }
    for (i = 1; i < NROWS && s_rows[i].id != id; i++)
        ;
    if (i >= NROWS)
        return;
    cfgSetInt("Input", layoutKey(), 5);
    e = find(g, GMR_ENM, 0x17d5);
    for (i = 0; i < gmrEnumCount(e); i++)
        if (gmrEnumGetValue(e, i) == 5) {
            gmrEnumSelect(e, i, 1);
            break;
        }
    col = gmrHotKeyColumn(from);
    memset(&fb, 0, sizeof(fb));
    gmrHotKeyGet(from, col, &fb);
    for (i = 1; i < NROWS; i++) {
        GMPADDR *w = find(g, GMR_HKY, s_rows[i].id);
        for (c = 0; c < 2; c++) {
            INPBIND wb;
            if (w == from && c == col)
                continue;
            memset(&wb, 0, sizeof(wb));
            gmrHotKeyGet(w, c, &wb);
            if (inpBindConflict(&fb, &wb)) {
                wb.count = 0;
                gmrHotKeySet(w, c, &wb);
            }
        }
    }
    rowsToMap(g, inpOwnMap(s_player));
}

/* @ 0x4c3c90  GMP_TIMER: the explanation - the focused row's binding against the other player's race map */
static void explain(GMPGROUP *g)
{
    GMPADDR *s = find(g, 0, 0x17d6), *f = gmpGroupGetFocus(g, NULL, NULL);
    INPUTMAP *other;
    INPBIND fb;
    UINT_PTR fmt;
    int i, c;
    gmrStaticSetText(s, (UINT_PTR)"");
    if (!f)
        return;
    for (i = 1; i < NROWS && s_rows[i].id != f->nmb; i++)
        ;
    if (i >= NROWS)
        return;
    memset(&fb, 0, sizeof(fb));
    gmrHotKeyGet(f, gmrHotKeyColumn(f), &fb);
    other = inpRaceMap(s_player == 0 ? 1 : 0);
    fmt = s_player == 0 ? 0x285c : 0x285b;          /* "Conflicts with player #2 / #1, key %s" */
    for (i = 1; i < NROWS; i++)
        for (c = 0; c < 2; c++) {
            INPBIND *b = inpMapBind(other, s_rows[i].action, c);
            if (b && inpBindConflict(&fb, b)) {
                gmrStaticSetText(s, (UINT_PTR)crsConvertPtr(fmt), crsConvertPtr((UINT_PTR)s_rows[i].id));
                gmrStaticSetStyle(s, g_fontSmash20, 1, 0xffffff, 0);
                return;
            }
        }
    gmrStaticSetStyle(s, g_fontSmash20, 1, 0xd0d0d0, 0);
    gmrStaticSetText(s, 0x285a);                    /* "No conflicts" */
}

/* @ 0x4c3e50  0x280 (a row wants to capture): only the keyboard and the player's joystick on.
 * Modern ([Controls] Gamepad): the modern pads stay on (as at a race, gminput.c), so the pad keeps the menus. */
static void captureDevices(void)
{
    char name[0x100];
    int kbdJoy = playerJoy(name, sizeof(name)), i;
    for (i = 0; i < inpDevCount(); i++) {
        INPDEV *d = inpDevGet(i);
        if (d->type == INPDEV_KEYBOARD)
            d->enabled = 1;
        else if (d->type == INPDEV_JOYSTICK) {
            d->enabled = kbdJoy && !_stricmp(name, d->name);
            if (g_modern.gamepad && (d->backend == INPB_XINPUT || d->backend == INPB_HID))
                d->enabled = 1;
        } else
            d->enabled = 0;
    }
}

/* @ 0x4c3600  the places from dlgCONTROL_PLAYER (keys named "none" have none), the frame's from rectLines */
static int layout(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NPARTS; i++) {
        GMPADDR *a = find(g, s_parts[i].cls, s_parts[i].id);
        if (!a)
            return 0;
        if (!_stricmp(s_parts[i].key, "none"))
            continue;
        if (!gmrDialogLayout(a, "dlgCONTROL_PLAYER", s_parts[i].key))
            return 0;
        if (s_parts[i].cls == GMR_ENM && !gmrDialogEnumLayout(a, "dlgCONTROL_PLAYER", s_parts[i].key))
            return 0;
    }
    if (!find(g, GMR_STT, 0x2847))
        return 0;
    gmrDialogLayout(find(g, GMR_STT, 0x2847), "dlgCONTROL_PLAYER", "rectLines");
    return 1;
}

/* @ 0x4c3030  the widgets: the frame and the rows (rows 1/24 high, 1/60 apart, the frame's top and bottom moved
 * down by 0.0270833; the frame 24 pixels wider on the left and 8 on the right), the enums and the explanation */
static int create(GMPGROUP *g)
{
    static const union {
        unsigned u;
        float f;
    } k058 = {0x3d6eeeef}, k041 = {0x3d2aaaab}, k027 = {0x3cdddddeu}, k010 = {0x3c2aaaab}, k016 = {0x3c888889};
    float a[4], b[4], r[4];
    int i;
    /* A: the previous row, B: the next one (0x4c3030's two rectangles, x87 sums rounded to float) */
    b[0] = 0.14125f;
    b[1] = 0.15f;
    b[2] = 0.80375f;
    b[3] = 0.19166668f;
    a[0] = 0.14125f;
    a[1] = (float)((double)0.15f + (double)k058.f);
    a[2] = 0.80375f;
    a[3] = (float)((double)0.15f + (double)k058.f + (double)k041.f);
    for (i = 0; i < NROWS; i++) {
        if (s_rows[i].id == 0x2847) {
            GMPADDR *s;
            a[1] = (float)((double)a[1] + (double)k027.f);
            b[1] = a[1];
            a[3] = (float)((double)a[3] + (double)k027.f);
            b[3] = (float)((double)a[3] + (double)k010.f);
            a[0] = a[0] - 24.0f / (float)g_screenW;    /* (replaced by rectLines in layout()) */
            a[2] = 8.0f / (float)g_screenW + a[2];
            s = gmpGroupCreateMember(g, GMR_STT, s_rows[i].id, 6);
            gmpSetRect(s, a);
            gmrStaticSetStyle(s, g_fontSmash26, 0x200001, 0xd0d0d0, 0);
            gmrStaticSetLine(s, 0x400000, 1);
            gmrStaticSetLine(s, 0x100000, 1);
        } else {
            GMPADDR *w = gmpGroupCreateMember(g, GMR_HKY, s_rows[i].id, 0x2006);
            if (!w)
                return 0;
            gmpSetRect(w, b);
            gmrHotKeySetup(w, (UINT_PTR)(unsigned short)s_rows[i].id, NULL, 0.34f, 0.7f);
        }
        memcpy(a, b, sizeof(a));
        b[1] = (float)((double)a[3] + (double)k016.f);
        b[3] = (float)((double)a[3] + (double)k016.f + (double)k041.f);
    }
    memcpy(r, b, sizeof(r));
    for (i = 0; i < NPARTS; i++) {
        if (s_parts[i].cls == GMR_ENM) {
            GMPADDR *e = gmpGroupCreateMember(g, GMR_ENM, s_parts[i].id, 0x2006);
            if (!e)
                return 0;
            gmpSetRect(e, r);
            gmrEnumSetup(e, s_parts[i].text ? (UINT_PTR)(unsigned short)s_parts[i].text : (UINT_PTR)"", NULL, 0.5f, 1);
            gmrEnumSetValueWidth(e, 0.7f);
            gmrEnumSetup(e, 0, NULL, 0.4f, 1);
            if (s_parts[i].id == 0x17d4) {
                gmrEnumAdd(e, 0xaab6, 0);
                gmrEnumAdd(e, 0xaab7, 1);
            }
        } else if (s_parts[i].cls == GMR_STT)
            gmrStaticSetStyle(gmpGroupCreateMember(g, GMR_STT, s_parts[i].id, 6), g_fontSmash20, 1, 0xd0d0d0, 0);
    }
    layout(g);
    /* @ 0x4c33a0  player 1 first */
    gmrEnumSelect(find(g, GMR_ENM, 0x17d4), 0, 0);
    s_player = 0;
    playerChosen(g);
    return 1;
}

/* @ 0x4c3320 */
static void destroy(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NROWS; i++)
        gmpDestroyAddressPtr(find(g, s_rows[i].id == 0x2847 ? GMR_STT : GMR_HKY, s_rows[i].id));
    for (i = 0; i < NPARTS; i++)
        gmpDestroyAddressPtr(find(g, s_parts[i].cls, s_parts[i].id));
}

/* @ 0x4c2f70  the page: 0xe build (then 0x26f fades the widgets in), 0xf every device on again (0x4c33e0:
 * 0x4e5070(1)) and remove, 3 the explanation, 0x7c a change, 0x280 a capture's devices */
int optCtrlProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    (void)param;
    switch (msg) {
    case GMP_INIT_DIALOG:
        if (!create(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        gmsiSetMode(1);
        destroy(g);
        return 1;
    case GMP_TIMER:
        explain(g);
        return 1;
    case GMP_NOTIFY:
        notify(g, from);
        return 1;
    case 0x280:
        captureDevices();
        return 1;
    }
    return 1;
}
