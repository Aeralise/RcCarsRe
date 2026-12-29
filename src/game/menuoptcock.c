/* The Options screen's "Cockpit options" page (handler 0x4c1ae0): table 0x56e978 ({key, id}) of four No / Yes rows -
 * Opponent list (`&ENM` 0x278b, Cockpit/ShowList), Map (0x278a, Cockpit/ShowMap), Direction arrows (0x2789,
 * Cockpit/DirectArrow) and the chat's messages (0x2788: 0x2790 / 0x2791 = Player/AutoChatPrior 0 / 1, also set on
 * the race's chat console 0x4adb10) - and a picture of the cockpit: five `&SHS` shot lists on the same place
 * (0xdac the whole cockpit opt_cock_all, then 0xdad arrows, 0xdae map, 0xdaf list, 0xdb0 chat with their pictures
 * _0 / _1) under the caption 0xdb1 (0xa2e4). A part's picture is hidden while its row says No; the focused row's
 * part shows its second picture and pulses (0x4c21a0). Places from Settings\dlgOPT_COCK (table 0x56e908, 0x4c24a0,
 * again at 0x85). The rows are written back when the page goes (0x4c20e0). */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gamefont.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "chat.h"

static const struct {
    const char *key;
    int id;
} s_rows[] = {                                          /* 0x56e978 */
    {"ShowList", 0x278b}, {"ShowMap", 0x278a}, {"DirectArrow", 0x2789}, {"AutoChatPrior", 0x2788}};
#define NROWS ((int)(sizeof(s_rows) / sizeof(s_rows[0])))

static const struct {
    int nmb;
    unsigned cls;
    const char *key;
} s_parts[] = {                                         /* 0x56e908 */
    {0xdac, GMR_SHS, "shotlist"}, {0xdad, GMR_SHS, "shotlist"}, {0xdae, GMR_SHS, "shotlist"},
    {0xdaf, GMR_SHS, "shotlist"}, {0xdb0, GMR_SHS, "shotlist"}, {0xdb1, GMR_STT, "shotlistName"}};
#define NPARTS ((int)(sizeof(s_parts) / sizeof(s_parts[0])))

/* the row and the shot list that shows its part (0x4c21a0) */
static const int s_link[4][2] = {{0x2789, 0xdad}, {0x278a, 0xdae}, {0x278b, 0xdaf}, {0x2788, 0xdb0}};

static const float s_uv[4] = {0.0f, 0.0f, 1.0f, 0.765625f};    /* 0x56e9a0 */
static float s_pulse = 0.5f;            /* 0x56e9b0 */
static int s_pulseFocus = -1;           /* 0x56e9b4 the focused row's id at the last frame */

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

/* @ 0x4c24a0  the places from dlgOPT_COCK */
static int layout(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NPARTS; i++) {
        GMPADDR *a = gmpGroupFind(g, s_parts[i].cls, s_parts[i].nmb);
        if (!a || !gmrDialogLayout(a, "dlgOPT_COCK", s_parts[i].key))
            return 0;
    }
    return 1;
}

/* @ 0x4c21a0  GMP_TIMER (and after reading): every part's picture hidden while its row says No; else the focused
 * row's part shows its second picture with an alpha pulsing 0.1 .. 1 (sin of a 0.5 s period, restarting at 0.25 s
 * when the focus moves), the others the first one at full alpha */
static void pictures(GMPGROUP *g)
{
    GMPADDR *f = gmpGroupGetFocus(g, NULL, NULL);
    int focus = f ? f->nmb : 0, i;
    float alpha;
    s_pulse -= g_gmp.dt;
    if (s_pulse < 0.0f)
        s_pulse = (float)((double)0.5f - (double)-s_pulse);
    if (s_pulseFocus != focus)
        s_pulse = 0.25f;
    s_pulseFocus = focus;
    if (s_pulse > 0.0f)
        alpha = (float)(sin((double)s_pulse * (double)6.2831855f) * (double)0.9f + (double)0.1f);
    else
        alpha = 0.1f;
    for (i = 0; i < 4; i++) {
        int on = gmrEnumGetIndex(gmpGroupFind(g, 0, s_link[i][0]));
        GMPADDR *s = gmpGroupFind(g, GMR_SHS, s_link[i][1]);
        if (!on) {
            gmrShotListHideMain(s, 1);
            gmrShotListSetAlpha(s, 1.0f);
            continue;
        }
        gmrShotListHideMain(s, 0);
        gmrShotListSelect(s, focus == s_link[i][0], 0);
        gmrShotListSetAlpha(s, focus == s_link[i][0] ? alpha : 1.0f);
    }
}

/* @ 0x4c2010  the settings into the rows. (A missing variable leaves the last value; the original's first value
 * is then its group pointer, an index no enum has: kept as -1 here.) */
static int readSettings(GMPGROUP *g)
{
    int i, v = -1;
    for (i = 0; i < NROWS; i++) {
        GMPADDR *a = gmpGroupFind(g, 0, s_rows[i].id);
        if (s_rows[i].id == 0x2788) {
            if (cfgGetInt("Player", "AutoChatPrior", &v))
                v = v != 0;
        } else
            cfgGetInt("Cockpit", s_rows[i].key, &v);
        gmrEnumSelect(a, v, 0);
    }
    pictures(g);
    return 1;
}

/* @ 0x4c20e0  the rows into the settings; the chat's choice also onto the race's chat console */
static void writeSettings(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NROWS; i++) {
        GMPADDR *a = gmpGroupFind(g, 0, s_rows[i].id);
        int k = gmrEnumGetIndex(a), v = gmrEnumGetValue(a, gmrEnumGetIndex(a));
        if (s_rows[i].id == 0x2788) {
            cfgSetInt("Player", s_rows[i].key, v);
            if (g_chatRace)
                chatSetPrior(g_chatRace, v);
        } else
            cfgSetInt("Cockpit", s_rows[i].key, k);
    }
}

/* a shot list of the cockpit picture: its pictures, the first or the given one chosen */
static void shots(GMPGROUP *g, int nmb, const float *r, const char *p0, const char *p1, int sel)
{
    GMPADDR *a = gmpGroupCreateMember(g, GMR_SHS, nmb, 6);
    gmpSetRect(a, r);
    gmrShotListSetUV(a, s_uv);
    gmrShotListAdd(a, NULL, p0, 0);
    if (p1)
        gmrShotListAdd(a, NULL, p1, 0);
    gmrShotListSelect(a, sel, 0);
}

/* @ 0x4c1c10  the rows (1/24 high, 1/60 apart from 0.2), the caption and the picture */
static int create(GMPGROUP *g)
{
    float r[4];
    double t;
    GMPADDR *a;
    int i;
    r[0] = kf(0x3e0f5c29);                      /* 0.14 */
    r[1] = kf(0x3e4ccccd);                      /* 0.2 */
    r[2] = kf(0x3f266666);                      /* 0.65 */
    r[3] = kf(0x3e777778);                      /* 0.24166667 */
    for (i = 0; i < NROWS; i++) {
        if (!(a = gmpGroupCreateMember(g, GMR_ENM, s_rows[i].id, 0x2006)))
            return 0;
        gmpSetRect(a, r);
        gmrEnumSetup(a, (UINT_PTR)(unsigned short)s_rows[i].id, NULL, 0.5f, 1);
        if (s_rows[i].id == 0x2788) {
            gmrEnumAdd(a, 0x2790, 0);
            gmrEnumAdd(a, 0x2791, 1);
        } else
            gmrEnumNoYes(a);
        gmrEnumSetValueWidth(a, kf(0x3f19999a));        /* 0.6 */
        t = (double)r[3] + (double)kf(0x3c888889);
        r[1] = (float)t;
        r[3] = (float)(t + (double)kf(0x3d2aaaab));
    }
    r[2] = (float)((double)r[0] + (double)0.23125f);
    r[1] = kf(0x3f2eeeef);                      /* 0.68333334 */
    r[3] = kf(0x3f39999a);                      /* 0.725 */
    a = gmpGroupCreateMember(g, GMR_STT, 0xdb1, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 2);
    gmrStaticSetLine(a, 0x400000, 0xffffff);
    gmrStaticSetText(a, 0xa2e4);
    r[0] = kf(0x3eb147ae);                      /* 0.34625 */
    r[1] = kf(0x3f0b851f);                      /* 0.545 */
    r[2] = kf(0x3f2a8f5c);                      /* 0.66625 */
    r[3] = kf(0x3f5f258c);                      /* 0.87166667 */
    shots(g, 0xdac, r, "opt_cock_all", NULL, 0);
    shots(g, 0xdad, r, "opt_cock_a_0", "opt_cock_a_1", 0);
    shots(g, 0xdae, r, "opt_cock_m_0", "opt_cock_m_1", 1);
    shots(g, 0xdaf, r, "opt_cock_l_0", "opt_cock_l_1", 0);
    shots(g, 0xdb0, r, "opt_cock_c_0", "opt_cock_c_1", 0);
    layout(g);
    return readSettings(g);
}

/* @ 0x4c1f50 */
static void destroy(GMPGROUP *g)
{
    int i;
    for (i = 0xdb0; i >= 0xdac; i--)
        gmpDestroyAddressPtr(gmpGroupFind(g, GMR_SHS, i));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, 0xdb1));
    for (i = 0; i < NROWS; i++)
        gmpDestroyAddressPtr(gmpGroupFind(g, GMR_ENM, s_rows[i].id));
}

/* @ 0x4c1ae0  the page: 3 the pictures, 0xe build (then 0x26f fades it in), 0xf write back and remove, 0x85 (the
 * Settings changed) the places again */
int optCockProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    (void)from;
    (void)param;
    switch (msg) {
    case GMP_TIMER:
        pictures(g);
        return 1;
    case GMP_INIT_DIALOG:
        if (!create(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        writeSettings(g);
        destroy(g);
        return 1;
    case 0x85:
        layout(g);
        return 1;
    }
    return 1;
}
