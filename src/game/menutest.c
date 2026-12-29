/* Rebuild only, not in the original: test aids for the menus, run as developer console commands (src\modern\devmode.c,
 * also queued by RCCARSRE_DEVCMDS), so screens can be driven at the game layer without key or mouse input:
 *   click <hex id>        a click (message 0x73) on the top screen's button (`&BTN`) or message box button (`&MBB`,
 *                         0x8fd the first answer, 0x8fe the second) of that id; the widget itself refuses it when it
 *                         is not selectable, as for a real click (the log says so)
 *   mclick <hex id>       the same through the menus' mouse dispatcher (gmsi.c): a click at the widget's centre,
 *                         the top screen's hit test and busy state deciding what gets it, as for the real mouse
 *   mclickat <x> <y>      a click at that point (screen fractions), as mclick
 *   pick <hex id> <value>the top screen's enum (`&ENM`) of that id set to the choice with that value, the group
 *                         notified as the enum's own arrows do (refused when the enum is not selectable)
 *   garage                the garage's state into the log (menugarage.c)
 *   pad <state>           slot 0's pad held in a state (buttons, D-pad, left stick; gamepad.c padTestState) until
 *                         the next `pad`; `pad off` the real pad again - the menus' pad path without OS input
 * Every command logs what it did ("menutest: ..."). */
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gamepad.h"
#include "gmp.h"
#include "gmrwidget.h"
#include "gminput.h"
#include "menutest.h"

static int selectable(const GMPADDR *a)
{
    return a && a->magic == GMP_MAGIC && (a->flags & GMPA_SELECTABLE) && !(a->flags & GMPA_DISABLED);
}

static int cmdClick(int id)
{
    GMPGROUP *g = gmpGetTopScreen();
    GMPADDR *a;
    int pos[2] = {0, 0};
    if (!g) {
        logMsg("menutest: click 0x%x: no screen", id);
        return 0;
    }
    if (!(a = gmpGroupFind(g, GMR_BTN, id)) && !(a = gmpGroupFind(g, GMR_MBB, id))) {
        logMsg("menutest: click 0x%x: the top screen has no such button", id);
        return 0;
    }
    logMsg("menutest: click 0x%x (%s)", id, selectable(a) ? "selectable" : "NOT selectable: refused by the widget");
    gmpSendMsg(a, 0x71, pos, NULL);         /* the mouse over it (the focus), then the click */
    gmpSendMsg(a, 0x73, pos, NULL);
    return 1;
}

/* the mouse's way: the widget's centre through the menus' mouse dispatcher (gmsi.c 0x4e5420: the top screen's busy
 * state, its hit test, 0x71, 0x73) */
static int cmdMouseClick(int id)
{
    GMPGROUP *g = gmpGetTopScreen();
    GMPADDR *a, *hit;
    float r[4], p[2];
    if (!g || (!(a = gmpGroupFind(g, GMR_BTN, id)) && !(a = gmpGroupFind(g, GMR_MBB, id)) &&
               !(a = gmpGroupFind(g, GMR_ENM, id)))) {
        logMsg("menutest: mclick 0x%x: the top screen has no such widget", id);
        return 0;
    }
    gmpGetRect(a, r);
    p[0] = (r[0] + r[2]) * 0.5f;
    p[1] = (r[1] + r[3]) * 0.5f;
    hit = gmpGroupHitTest(g, p, 0);
    logMsg("menutest: mclick 0x%x at %.3f %.3f: %s, the hit test finds 0x%x, the screen is %s", id, p[0], p[1],
           selectable(a) ? "selectable" : "NOT selectable", hit ? hit->nmb : 0,
           gmpGroupIsBusy(g) ? "BUSY (the click is dropped)" : "not busy");
    gmsiTestClick(p);
    return 1;
}

static int cmdPick(int id, int value)
{
    GMPGROUP *g = gmpGetTopScreen();
    GMPADDR *a = g ? gmpGroupFind(g, GMR_ENM, id) : NULL;
    int index;
    if (!a) {
        logMsg("menutest: pick 0x%x: the top screen has no such enum", id);
        return 0;
    }
    if (!selectable(a)) {
        logMsg("menutest: pick 0x%x %i: the enum is NOT selectable, refused", id, value);
        return 0;
    }
    gmrEnumSelectValue(a, value, 0);
    index = gmrEnumGetIndex(a);
    logMsg("menutest: pick 0x%x value %i (index %i)", id, value, index);
    gmpGroupSendMsg(g, GMP_NOTIFY, &index, a);
    return 1;
}

/* pad <state>: slot 0's pad held in that state until the next `pad` (gamepad.c padTestState): buttons A B X Y LB RB
 * BACK START, the D-pad UP DOWN LEFT RIGHT, the left stick LUP LDOWN LLEFT LRIGHT (full), joined by '+'; "-" nothing
 * held, "off" the real pad again */
static int cmdPad(const char *arg)
{
    static const struct {
        const char *name;
        unsigned button;
        int dpad;
        float lx, ly;
    } k[] = {{"A", PADB_A, -1, 0, 0}, {"B", PADB_B, -1, 0, 0}, {"X", PADB_X, -1, 0, 0}, {"Y", PADB_Y, -1, 0, 0},
             {"LB", PADB_LB, -1, 0, 0}, {"RB", PADB_RB, -1, 0, 0}, {"BACK", PADB_BACK, -1, 0, 0},
             {"START", PADB_START, -1, 0, 0}, {"UP", 0, 0, 0, 0}, {"RIGHT", 0, 2, 0, 0}, {"DOWN", 0, 4, 0, 0},
             {"LEFT", 0, 6, 0, 0}, {"LUP", 0, -1, 0, -1}, {"LDOWN", 0, -1, 0, 1}, {"LLEFT", 0, -1, -1, 0},
             {"LRIGHT", 0, -1, 1, 0}};
    PADSTATE st;
    char buf[64], *t;
    int i;
    if (!_stricmp(arg, "off")) {
        padTestState(NULL);
        logMsg("menutest: pad off (the real pad again)");
        return 1;
    }
    memset(&st, 0, sizeof(st));
    st.dpad = -1;
    lstrcpynA(buf, arg, sizeof(buf));
    for (t = strtok(buf, "+"); t; t = strtok(NULL, "+")) {
        if (!strcmp(t, "-"))
            continue;
        for (i = 0; i < (int)(sizeof(k) / sizeof(k[0])); i++)
            if (!_stricmp(t, k[i].name))
                break;
        if (i == (int)(sizeof(k) / sizeof(k[0]))) {
            logMsg("menutest: pad: unknown `%s`", t);
            return 0;
        }
        st.buttons |= k[i].button;
        if (k[i].dpad >= 0)
            st.dpad = k[i].dpad;
        if (k[i].lx != 0.0f)
            st.lx = k[i].lx;
        if (k[i].ly != 0.0f)
            st.ly = k[i].ly;
    }
    padTestState(&st);
    logMsg("menutest: pad %s (buttons %04x dpad %i lx %.0f ly %.0f)", arg, st.buttons, st.dpad, st.lx, st.ly);
    return 1;
}

int menuTestCommand(int argc, char **argv)
{
    if (argc < 1)
        return 0;
    if (!_stricmp(argv[0], "pad")) {
        if (argc < 2)
            logMsg("menutest: pad <A|B|X|Y|LB|RB|BACK|START|UP|DOWN|LEFT|RIGHT|LUP|LDOWN|LLEFT|LRIGHT[+...]|-|off>");
        else
            cmdPad(argv[1]);
        return 1;
    }
    if (!_stricmp(argv[0], "click")) {
        if (argc < 2)
            logMsg("menutest: click <hex id>");
        else
            cmdClick((int)strtol(argv[1], NULL, 16));
        return 1;
    }
    if (!_stricmp(argv[0], "mclick")) {
        if (argc < 2)
            logMsg("menutest: mclick <hex id>");
        else
            cmdMouseClick((int)strtol(argv[1], NULL, 16));
        return 1;
    }
    if (!_stricmp(argv[0], "mclickat")) {   /* mclickat <x> <y>: a click at that point (screen fractions) through
                                             * the menus' mouse dispatcher, as mclick */
        float p[2];
        GMPADDR *hit;
        if (argc < 3) {
            logMsg("menutest: mclickat <x> <y>");
            return 1;
        }
        p[0] = (float)atof(argv[1]);
        p[1] = (float)atof(argv[2]);
        hit = gmpGroupHitTest(gmpGetTopScreen(), p, 0);
        logMsg("menutest: mclickat %.3f %.3f: the hit test finds 0x%x", p[0], p[1], hit ? hit->nmb : 0);
        gmsiTestClick(p);
        return 1;
    }
    if (!_stricmp(argv[0], "pick")) {
        if (argc < 3)
            logMsg("menutest: pick <hex id> <value>");
        else
            cmdPick((int)strtol(argv[1], NULL, 16), atoi(argv[2]));
        return 1;
    }
    if (!_stricmp(argv[0], "garage")) {
        menuGarageTestLog();
        return 1;
    }
    return 0;
}
