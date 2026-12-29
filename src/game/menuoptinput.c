/* The Options screen's "Input devices" page (handler 0x4c2500): for player 1 and player 2 a title (0x1770 /
 * 0x1771 "staticPlayer", 0xaa50 / 0xaa51), the control type (`&ENM` 0x1772 / 0x1776, 0xaa57: 0xaa58 / 0xaa59 / 0xaa5a,
 * Input/KbdJoy1 / KbdJoy2), the joystick (`&ENM` 0x1773 / 0x1777, 0xaa52: "none" 0x13 and every DirectInput
 * joystick by its product name, Input/Joy1Name / Joy2Name), its sensitivity and dead zone (`&SLD` 0x1774 / 0x1778,
 * 0x1775 / 0x1779, 0 .. 100 in steps of 10, Input/Joy?Sens / Joy?DZone). Table 0x56ea70, places from
 * Settings\dlgCONTROL (the player-2 widgets and 0x1771 lowered by plr2YShift). The joystick needs a control type
 * other than the first, the sliders a joystick (0x4c2e60). The page writes its values back when it goes (0x4c2a40);
 * they reach Saves\RCCars.crs at the exit (cfg.c). */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "gamefont.h"
#include "gminput.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "settings.h"
#include "modern.h"

static const struct {
    int id;
    unsigned cls;
    const char *key;
    unsigned text;
} s_parts[] = {                                         /* 0x56ea70 */
    {0x1770, GMR_STT, "staticPlayer", 0xaa50},   {0x1771, GMR_STT, "staticPlayer", 0xaa51},
    {0x1772, GMR_ENM, "enumCtrlType", 0xaa57},   {0x1773, GMR_ENM, "enumJoystick", 0xaa52},
    {0x1774, GMR_SLD, "sliderJoySens", 0xaa53},  {0x1775, GMR_SLD, "sliderJoyDead", 0xaa54},
    {0x1776, GMR_ENM, "enumCtrlType", 0xaa57},   {0x1777, GMR_ENM, "enumJoystick", 0xaa52},
    {0x1778, GMR_SLD, "sliderJoySens", 0xaa53},  {0x1779, GMR_SLD, "sliderJoyDead", 0xaa54}};
#define NPARTS ((int)(sizeof(s_parts) / sizeof(s_parts[0])))

static GMPADDR *find(GMPGROUP *g, unsigned cls, int id)
{
    return gmpGroupFind(g, cls, id);
}

/* @ 0x4c2d40  the enums' items: the control types, or "none" and the joysticks (the item's value: the device's
 * number; the original keeps the device object and asks it for its name) */
static int fillEnum(GMPADDR *a)
{
    int i;
    switch (a->nmb) {
    case 0x1772:
    case 0x1776:
        gmrEnumAdd(a, 0xaa58, 0);
        gmrEnumAdd(a, 0xaa59, 1);
        gmrEnumAdd(a, 0xaa5a, 2);
        return 1;
    case 0x1773:
    case 0x1777:
        gmrEnumAdd(a, 0x13, 0);
        for (i = 0; i < inpDevCount(); i++) {
            INPDEV *d = inpDevGet(i);
            if (d && d->type == 3)
                gmrEnumAdd(a, (UINT_PTR)d->name, i + 1);
        }
        return 1;
    }
    return 0;
}

/* @ 0x4c2c10  the places from dlgCONTROL (keys named "none" have none); player 2's lowered by plr2YShift */
static int layout(GMPGROUP *g)
{
    float r[4], h;
    int i, shift;
    for (i = 0; i < NPARTS; i++) {
        GMPADDR *a = find(g, s_parts[i].cls, s_parts[i].id);
        if (!a)
            return 0;
        if (!_stricmp(s_parts[i].key, "none"))
            continue;
        if (!gmrDialogLayout(a, "dlgCONTROL", s_parts[i].key))
            return 0;
        if (s_parts[i].cls == GMR_ENM && !gmrDialogEnumLayout(a, "dlgCONTROL", s_parts[i].key))
            return 0;
        if (s_parts[i].id == 0x1771 || (s_parts[i].id > 0x1775 && s_parts[i].id < 0x177a)) {
            gmpGetRect(a, r);
            if (!setGetInt("dlgCONTROL", "plr2YShift", &shift))
                return 0;
            h = r[3] - r[1];
            /* the original divides the 600-unit shift by the screen's height in pixels (right at 800 x 600 only;
             * at 1440 lines player 2's widgets land on player 1's); modern (UiScale auto or other than 1): by 600 */
            r[1] = (float)shift / (modernUiOriginal() ? (float)g_screenH : 600.0f) + r[1];
            r[3] = h + r[1];
            gmpSetRect(a, r);
        }
    }
    return 1;
}

/* @ 0x4c2e60  the joystick only with a control type other than the first, the sliders only with a joystick */
static void enableParts(GMPGROUP *g)
{
    int p, on;
    for (p = 0; p < 2; p++) {
        int base = p ? 0x1776 : 0x1772;
        GMPADDR *joy = find(g, GMR_ENM, base + 1);
        on = gmrEnumGetIndex(find(g, GMR_ENM, base)) != 0;
        gmpGroupSetSelectable(g, joy, on);
        if (on && gmrEnumGetIndex(joy) == 0)
            on = 0;
        gmpGroupSetSelectable(g, find(g, GMR_SLD, base + 2), on);
        gmpGroupSetSelectable(g, find(g, GMR_SLD, base + 3), on);
    }
}

/* @ 0x4c2790  the settings into the widgets */
static void readSettings(GMPGROUP *g)
{
    static const char *keys[2][5] = {{"KbdJoy1", "Joy1Name", "Joy1Sens", "Joy1DZone"},
                                     {"KbdJoy2", "Joy2Name", "Joy2Sens", "Joy2DZone"}};
    char name[0x100];
    int p, v, on, k;
    for (p = 0; p < 2; p++) {
        int base = p ? 0x1776 : 0x1772;
        GMPADDR *a;
        v = 0;
        cfgGetInt("Input", keys[p][0], &v);
        gmrEnumSelect(find(g, GMR_ENM, base), v == 1 ? 1 : v == 2 ? 2 : 0, 0);
        name[0] = 0;
        cfgGetStr("Input", keys[p][1], name, sizeof(name));
        a = find(g, GMR_ENM, base + 1);
        if (!name[0] || (k = gmrEnumFind(a, name)) == -1) {
            gmrEnumSelect(a, 0, 0);
            on = 0;
        } else {
            gmrEnumSelect(a, k, 0);
            on = 1;
        }
        v = 0;
        cfgGetInt("Input", keys[p][2], &v);
        a = find(g, GMR_SLD, base + 2);
        gmpGroupSetSelectable(g, a, on);
        gmrSliderSet(a, v);
        v = 0;
        cfgGetInt("Input", keys[p][3], &v);
        a = find(g, GMR_SLD, base + 3);
        gmpGroupSetSelectable(g, a, on);
        gmrSliderSet(a, v);
    }
    enableParts(g);
}

/* @ 0x4c2a40  the widgets into the settings (a player without a joystick: an empty name, the sliders kept) */
static void writeSettings(GMPGROUP *g)
{
    static const char *keys[2][4] = {{"KbdJoy1", "Joy1Name", "Joy1Sens", "Joy1DZone"},
                                     {"KbdJoy2", "Joy2Name", "Joy2Sens", "Joy2DZone"}};
    int p, i;
    for (p = 0; p < 2; p++)
        cfgSetInt("Input", keys[p][0], gmrEnumGetIndex(find(g, GMR_ENM, p ? 0x1776 : 0x1772)));
    for (p = 0; p < 2; p++) {
        int base = p ? 0x1776 : 0x1772;
        GMPADDR *a = find(g, GMR_ENM, base + 1);
        INPDEV *d;
        i = gmrEnumGetIndex(a);
        if (i == 0 || !(d = inpDevGet(gmrEnumGetValue(a, i) - 1))) {
            cfgSetStr("Input", keys[p][1], "");
            continue;
        }
        cfgSetStr("Input", keys[p][1], d->name);
        cfgSetInt("Input", keys[p][2], gmrSliderGet(find(g, GMR_SLD, base + 2)));
        cfgSetInt("Input", keys[p][3], gmrSliderGet(find(g, GMR_SLD, base + 3)));
    }
}

/* @ 0x4c2580  the widgets */
static int create(GMPGROUP *g)
{
    static const float r[4] = {0.0f, 0.0f, 0.1f, 0.1f};
    int i;
    for (i = 0; i < NPARTS; i++) {
        GMPADDR *a = gmpGroupCreateMember(g, s_parts[i].cls, s_parts[i].id, 0x2006);
        if (!a)
            return 0;
        gmpSetRect(a, r);
        if (s_parts[i].cls == GMR_ENM) {
            if (s_parts[i].text)
                gmrEnumSetup(a, s_parts[i].text, NULL, 0.5f, 1);
            else
                gmrEnumSetup(a, (UINT_PTR)"", NULL, 0.0f, 1);
            fillEnum(a);
            if (s_parts[i].id == 0x1773 || s_parts[i].id == 0x1777)
                gmrEnumSetFit(a, 1);
        } else if (s_parts[i].cls == GMR_SLD) {
            gmrSliderSetup(a, s_parts[i].text, NULL, 0.5f);
            gmrSliderSetup(a, 0, NULL, 0.4f);
            gmrSliderSetRange(a, 0, 100, 10);
        } else {
            gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 0);
            if (s_parts[i].text)
                gmrStaticSetText(a, s_parts[i].text);
            gmrStaticSetLine(a, 0x400000, 0xffffff);
        }
    }
    layout(g);
    readSettings(g);
    return 1;
}

/* @ 0x4c2750 */
static void destroy(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NPARTS; i++)
        gmpDestroyAddressPtr(find(g, s_parts[i].cls, s_parts[i].id));
}

/* @ 0x4c2500  the page: 0xe build (then 0x26f fades the widgets in), 0xf write back and remove, 0x7c a choice */
int optInputProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    (void)param;
    switch (msg) {
    case GMP_INIT_DIALOG:
        if (!create(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        writeSettings(g);
        destroy(g);
        return 1;
    case GMP_NOTIFY:                    /* @ 0x4c2e20 */
        if (from && (from->nmb == 0x1772 || from->nmb == 0x1773 || from->nmb == 0x1776 || from->nmb == 0x1777))
            enableParts(g);
        return 1;
    }
    return 1;
}
