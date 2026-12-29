/* The Mods screen's per-mod Settings page (not in the original: a modern addition of the rebuild, the user's wish
 * 2026-11-15, with the mods' Lua scripts, src\modern\luamod.c). A loaded mod whose script declared options with
 * rc.options{...} gets a "Settings" button on the Mods screen (src\game\menumods.c); it opens this page, built only
 * from the original's menu parts as the other menu pages:
 *  - a dialog on the menus' procedure 0x4de310 (gmrdlg.c gmrDialogProc: the background, the beams, the slide-in
 *    0x267 / out 0x268, the keyboard / mouse / gamepad focus 0x48eae0);
 *  - the header 0x4de840 (the mod's name, the big button OK, the small one back to "Mods"; both close the page, the
 *    values are already stored), a menu button 0x4de9b0 in the right column (Default values);
 *  - ROWS rows of the options, each row slot an `&SLD` (0x4ba0c0, its title shows the value) and an `&ENM` (a bool
 *    Off / On 0x4b5c70, an enum its values) of which the option's kind shows; the `messagebox_empty` frame (0x4acc30
 *    kind 1) around them;
 *  - more options than ROWS scroll (since 2026-12-04, a modder's wish: "there's already a scrollbar in the base
 *    game"; pages before): the tables' scroll bar `&VSB` (gmrvsb.c 0x4bd600) right of the rows - its arrows a row,
 *    its track a page -, Down on the last row / Up on the first one a row, PgDn / PgUp a page, the mouse wheel a
 *    row a notch (gmsi.c GMP_WHEEL). The row widgets stay; a scroll fills them again, so they need no new fade-in.
 * A change is stored at once (luamod.c luaModOptionSet: Saves\Mods\<mod>.ini next to the exe, the same file as
 * rc.setting / rc.setSetting) and the script's onOptionChanged(key, value) runs. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "font.h"
#include "gamefont.h"
#include "gminput.h"
#include "gmrwidget.h"
#include "gmrvsb.h"
#include "gmrdlg.h"
#include "gmr.h"
#include "racelogic.h"
#include "luamod.h"

#define ROWS 10
#define SPLIT 0.6f
#define VSB_CLASS GMP_FOURCC('&', 'V', 'S', 'B')

enum { ID_TITLE = 0xf00, ID_OK, ID_BACK, ID_DEFAULTS, ID_NOTE, ID_VSB, ID_SLD = 0xf20, ID_ENM = 0xf40 };
enum { T_SETTINGS, T_DEFAULTS, T_NONE, T_NOTE, T_COUNT };

/* English, Hungarian (code page 1250), Russian (1251), Polish (1250) */
static const char *const s_text[4][T_COUNT] = {
    {"Settings", "Default values", "This mod has no settings.", "Changes are saved at once."},
    {"Be\xe1ll\xedt\xe1sok", "Alap\xe9rt\xe9kek", "Ennek a modnak nincsenek be\xe1ll\xedt\xe1sai.",
     "A v\xe1ltoz\xe1sok azonnal ment\xf5" "dnek."},
    {"\xcd\xe0\xf1\xf2\xf0\xee\xe9\xea\xe8", "\xcf\xee \xf3\xec\xee\xeb\xf7\xe0\xed\xe8\xfe",
     "\xd3 \xfd\xf2\xee\xe3\xee \xec\xee\xe4\xe0 \xed\xe5\xf2 \xed\xe0\xf1\xf2\xf0\xee\xe5\xea.",
     "\xc8\xe7\xec\xe5\xed\xe5\xed\xe8\xff \xf1\xee\xf5\xf0\xe0\xed\xff\xfe\xf2\xf1\xff \xf1\xf0\xe0\xe7\xf3."},
    {"Ustawienia", "Warto\x9c\x63i domy\x9clne", "Ten mod nie ma ustawie\xf1.", "Zmiany s\xb9 zapisywane od razu."}};

static const float s_frame[4] = {0.075f, 0.15f, 0.7f, 0.855f};
#define COL_X0 0.105f
#define COL_X1 0.675f               /* the rows' right edge without the scroll bar */
#define BAR_X0 0.6375f              /* with it: the bar from here, the tables' width (menuchamp.c 0.04); the rows end
                                     * 0.01 before it */
#define BAR_W 0.04f
#define ROW_Y 0.175f
#define ROW_H 0.036f
#define ROW_STEP 0.05f

static char s_name[MAX_PATH];       /* the mod (modfs's name) */
static int s_zip;
static int s_top;                   /* the first option shown */
static char s_title[0x100];

static int langIndex(void)
{
    if (!_stricmp(g_langName, "Hungarian"))
        return 1;
    if (!_stricmp(g_langName, "Russian"))
        return 2;
    if (!_strnicmp(g_langName, "Pol", 3))
        return 3;
    return 0;
}

static const char *text(int t)
{
    return s_text[langIndex()][t];
}

/* the Mods screen's Settings button: the mod the page is for (call before pushing menuModOptsProc) */
void menuModOptsFor(const char *name, int zip)
{
    lstrcpynA(s_name, name, sizeof(s_name));
    s_zip = zip;
    s_top = 0;
}

/* the mod has options (its scripts run and declared some) */
int menuModOptsAvailable(const char *name, int zip)
{
    const LUAOPTION *o;
    return luaModOptions(name, zip, &o) > 0;
}

static void sliderTitle(const LUAOPTION *o, double v, char *out, int size)
{
    char num[32];
    _snprintf(num, sizeof(num), "%.6g", v);
    num[sizeof(num) - 1] = 0;
    _snprintf(out, size, "%.40s: %s", o->label, num);
    out[size - 1] = 0;
}

static int sliderIndex(const LUAOPTION *o, const char *v)
{
    double d = atof(v), n = (o->max - o->min) / o->step;
    int i = (int)((d - o->min) / o->step + 0.5);
    return i < 0 ? 0 : i > (int)(n + 0.5) ? (int)(n + 0.5) : i;
}

/* row slot k's slider or enum */
static GMPADDR *rowWidget(GMPGROUP *g, int k, int slider)
{
    return gmpGroupFind(g, slider ? GMR_SLD : GMR_ENM, (slider ? ID_SLD : ID_ENM) + k);
}

/* the row slot of a row widget, -1 for anything else */
static int slotOf(const GMPADDR *a)
{
    if (a && a->id == GMR_SLD && a->nmb >= ID_SLD && a->nmb < ID_SLD + ROWS)
        return a->nmb - ID_SLD;
    if (a && a->id == GMR_ENM && a->nmb >= ID_ENM && a->nmb < ID_ENM + ROWS)
        return a->nmb - ID_ENM;
    return -1;
}

static void showRow(GMPGROUP *g, GMPADDR *a, int on)
{
    gmpShowAddress(a, on);
    gmpGroupSetSelectable(g, a, on);
}

/* the row slots filled from the option s_top on (the slot's slider or enum shown by the option's kind, the rest
 * hidden), the scroll bar told; the focus stays on its slot */
static void fill(GMPGROUP *g)
{
    const LUAOPTION *opt;
    int n = luaModOptions(s_name, s_zip, &opt), bar = n > ROWS, k, j, slot;
    GMPADDR *focus = gmpGroupGetFocus(g, NULL, NULL), *vsb = gmpGroupFind(g, VSB_CLASS, ID_VSB), *shown[ROWS];
    slot = slotOf(focus);
    if (s_top > n - ROWS)
        s_top = n - ROWS;
    if (s_top < 0)
        s_top = 0;
    for (k = 0; k < ROWS; k++) {
        GMPADDR *sl = rowWidget(g, k, 1), *en = rowWidget(g, k, 0), *a = NULL;
        int i = s_top + k;
        float r[4];
        r[0] = COL_X0, r[1] = ROW_Y + (float)k * ROW_STEP, r[2] = bar ? BAR_X0 - 0.01f : COL_X1, r[3] = r[1] + ROW_H;
        if (i < n) {
            const LUAOPTION *o = &opt[i];
            char v[128];
            luaModOptionGet(s_name, s_zip, i, v, sizeof(v));
            if (o->type == LUAOPT_SLIDER) {
                char t[0x80];
                if ((a = sl) != NULL) {
                    sliderTitle(o, o->min + sliderIndex(o, v) * o->step, t, sizeof(t));
                    gmrSliderSetup(a, (UINT_PTR)t, g_fontSmash20, SPLIT);
                    gmrSliderSetRange(a, 0, (int)((o->max - o->min) / o->step + 0.5), 1);
                    gmrSliderSet(a, sliderIndex(o, v));
                }
            } else if ((a = en) != NULL) {
                char label[0x40];
                lstrcpynA(label, o->label, 60);
                gmrEnumClear(a);
                gmrEnumSetup(a, (UINT_PTR)label, g_fontSmash20, SPLIT, 1);
                gmrEnumSetValueWidth(a, 0.9f);
                if (o->type == LUAOPT_BOOL) {
                    gmrEnumOffOn(a);
                    gmrEnumSelect(a, !_stricmp(v, "true") || !strcmp(v, "1"), 0);
                } else {
                    int sel = 0;
                    for (j = 0; j < o->nValues; j++) {
                        gmrEnumAdd(a, (UINT_PTR)o->shown[j], j);
                        if (!strcmp(o->values[j], v))
                            sel = j;
                    }
                    gmrEnumSelect(a, sel, 0);
                }
            }
        }
        if (sl) {
            gmpSetRect(sl, r);
            showRow(g, sl, a == sl);
        }
        if (en) {
            gmpSetRect(en, r);
            showRow(g, en, a == en);
        }
        shown[k] = a;
    }
    if (vsb) {
        gmrVsbSetCount(vsb, n);
        gmrVsbSetPage(vsb, ROWS);
        gmrVsbSetPos(vsb, s_top);
        gmpShowAddress(vsb, bar);
    }
    for (k = slot; k >= 0; k--)         /* the focused slot's widget now (or the last row above it) */
        if (shown[k]) {
            if (shown[k] != focus)
                gmpGroupSetFocus(g, shown[k]);
            break;
        }
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, ID_NOTE), (UINT_PTR)"%s", text(n ? T_NOTE : T_NONE));
}

/* the rows moved by d options (to the ends at most); a single row through the bar (its step sound and pressed
 * arrow), more with the bar's sound only. 1 when they moved */
static int scrollBy(GMPGROUP *g, int d)
{
    const LUAOPTION *opt;
    int n = luaModOptions(s_name, s_zip, &opt), top = s_top + d;
    GMPADDR *vsb = gmpGroupFind(g, VSB_CLASS, ID_VSB);
    if (top > n - ROWS)
        top = n - ROWS;
    if (top < 0)
        top = 0;
    if (top == s_top)
        return 0;
    logLevel(6, "Mods screen: settings page: rows %i -> %i (by %i)\n", s_top + 1, top + 1, d);
    if (vsb && top - s_top == 1)
        gmrVsbStepDown(vsb);
    else if (vsb && top - s_top == -1)
        gmrVsbStepUp(vsb);
    else
        gmrPlaySound(2, vsb ? vsb->nmb : 0);
    s_top = top;
    fill(g);
    return 1;
}

/* the keys the focused widget left (0x8c to the dialog before its focus moves): Down on the last row / Up on the
 * first one scroll a row while there are more, PgDn / PgUp a page. 1 when used */
static int keys(GMPGROUP *g, const INPUTMAP *m)
{
    const LUAOPTION *opt;
    int n = luaModOptions(s_name, s_zip, &opt), slot = slotOf(gmpGroupGetFocus(g, NULL, NULL));
    if (!m || n <= ROWS)
        return 0;
    if (inpFired(m, INP_DOWN) && slot == ROWS - 1)
        return scrollBy(g, 1);
    if (inpFired(m, INP_UP) && slot == 0)
        return scrollBy(g, -1);
    if (inpFired(m, INP_PGDN))
        return scrollBy(g, ROWS);
    if (inpFired(m, INP_PGUP))
        return scrollBy(g, -ROWS);
    return 0;
}

static void build(GMPGROUP *g)
{
    float r[4], f;
    GMPADDR *a;
    int k;
    _snprintf(s_title, sizeof(s_title), "%s: %s", s_name, text(T_SETTINGS));
    s_title[sizeof(s_title) - 1] = 0;
    r[0] = COL_X0, r[1] = ROW_Y + (float)ROWS * ROW_STEP + 0.01f, r[2] = COL_X1, r[3] = r[1] + 0.05f;
    if ((a = gmpGroupCreateMember(g, GMR_STT, ID_NOTE, 6)) != NULL) {
        gmpSetRect(a, r);
        gmrStaticSetStyle(a, g_fontSmash20, FONT_PROP | FONT_ELLIPSIS, 0xd0d0d0, 0);
        gmrStaticSetText(a, (UINT_PTR)"");
    }
    gmrDialogHeader(g, (UINT_PTR)s_title, ID_TITLE, 0x2710, ID_OK, menuModsLabel(), ID_BACK);   /* OK, Mods */
    gmrDialogButton(g, 0, (UINT_PTR)text(T_DEFAULTS), ID_DEFAULTS, 1, 0, 0);
    for (k = 0; k < ROWS; k++) {        /* (row by row: the focus order) */
        gmpGroupCreateMember(g, GMR_SLD, ID_SLD + k, 0x2006);
        gmpGroupCreateMember(g, GMR_ENM, ID_ENM + k, 0x2006);
    }
    if ((a = gmpGroupCreateMember(g, VSB_CLASS, ID_VSB, 6)) != NULL) {     /* (as gmrtable.c 0x4bc290) */
        r[0] = BAR_X0, r[1] = ROW_Y, r[2] = BAR_X0 + BAR_W, r[3] = ROW_Y + (float)(ROWS - 1) * ROW_STEP + ROW_H;
        gmpSetRect(a, r);
        f = (float)(38.0 / (((double)r[3] - (double)r[1]) * 600.0));     /* the arrows' 38 pixels of 600 */
        gmrVsbSetOwner(a, g->addr, f, 1.0f - f);
    }
    fill(g);
    for (k = 1; k >= 0; k--)            /* the focus on the first row (its slider or enum) */
        if ((a = rowWidget(g, 0, k)) != NULL && (a->flags & GMPA_VISIBLE)) {
            gmpGroupSetFocus(g, a);
            break;
        }
}

static void notify(GMPGROUP *g, GMPADDR *from)
{
    const LUAOPTION *opt;
    int n = luaModOptions(s_name, s_zip, &opt), id = from ? from->nmb : 0, k = slotOf(from), i;
    char v[128];
    if (k >= 0 && (i = s_top + k) < n) {
        const LUAOPTION *o = &opt[i];
        if (o->type == LUAOPT_SLIDER) {
            char t[0x80];
            double d = o->min + gmrSliderGet(from) * o->step;
            _snprintf(v, sizeof(v), "%.14g", d);
            v[sizeof(v) - 1] = 0;
            sliderTitle(o, d, t, sizeof(t));
            gmrSliderSetup(from, (UINT_PTR)t, g_fontSmash20, SPLIT);
        } else if (o->type == LUAOPT_BOOL)
            lstrcpynA(v, gmrEnumGetIndex(from) ? "true" : "false", sizeof(v));
        else {
            int e = gmrEnumGetIndex(from);
            lstrcpynA(v, e >= 0 && e < o->nValues ? o->values[e] : o->def, sizeof(v));
        }
        luaModOptionSet(s_name, s_zip, i, v);
        return;
    }
    switch (id) {
    case ID_DEFAULTS:
        for (i = 0; i < n; i++) {
            luaModOptionGet(s_name, s_zip, i, v, sizeof(v));
            if (strcmp(v, opt[i].def))
                luaModOptionSet(s_name, s_zip, i, opt[i].def);
            n = luaModOptions(s_name, s_zip, &opt);     /* (the script may have been switched off meanwhile) */
        }
        fill(g);
        break;
    case ID_OK:
    case ID_BACK:                       /* (and Esc): back to the Mods screen */
        gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
        break;
    }
}

/* the page's handler on the menus' dialog procedure 0x4de310 (gmrDialogProc); 0 stops the dialog's own handling */
int menuModOptsProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMPGROUP *g = (GMPGROUP *)user;
    (void)self;
    switch (msg) {
    case GMP_INIT_DIALOG:
        build(g);
        logLevel(5, "Mods screen: the settings page of %s%s\n", s_name, s_zip ? ".zip" : "");
        break;
    case 0x265: {                       /* after the widgets: the frame, faded with them */
        GMPADDR *a = gmpGroupFind(g, GMR_STT, ID_NOTE);
        unsigned alpha = a ? gmpGetColor(a) & 0xff000000u : 0xff000000u;
        if (alpha)
            gmrPanelFrame(s_frame, 1, alpha | 0xffffffu, 4);
        break;
    }
    case 0x8c:                          /* keys the focused widget left: Down / Up at the ends, PgDn / PgUp */
        if (keys(g, (const INPUTMAP *)param))
            return 0;
        break;
    case 0x274:                         /* the scroll bar clicked: param the step (its position already moved) */
        if (param) {
            s_top += *(const int *)param;
            fill(g);
        }
        return 0;
    case GMP_WHEEL:                     /* the mouse wheel: param the notches, + up */
        if (param && !gmpGroupIsBusy(g))
            scrollBy(g, -*(const int *)param);
        return 0;
    case GMP_NOTIFY:
        notify(g, from);
        break;
    case 0x26b:                         /* slid out: the page goes, the Mods screen slides in again */
        gmpPopScreen(g, 1, 1, 1);
        return 0;
    }
    return 1;
}
