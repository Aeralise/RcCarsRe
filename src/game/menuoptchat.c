/* The Options screen's "Chat messages" page (handler 0x4bf770): table 0x56e458 ({nmb, class, Settings key, text}) -
 * a panel frame (`&STT` 0x164c, style 0x10, "staticFrameRect"), the caption (0x164b "staticHeader", 0xa92b,
 * underlined) and seven one-line entries (`&EDT` 0x1644 .. 0x164a, "edit1" .. "edit7", titles 0xa924 .. 0xa92a, at
 * most 0x3c characters) holding the network chat's prepared messages ChatMessages/Message1 .. Message7 (table
 * 0x56e4f8). Places and title shares from Settings\dlgOPT_CHATMSG (0x4bfa60; the entries' gap after the title is
 * editSpace pixels). The entries are written back when the page goes (0x4bf9f0); the configuration reaches
 * Saves\RCCars.crs at the exit (cfg.c). The messages are sent in a network race by the keys 1 .. 7 (the race
 * screen's 0x6f, src\game\racescr.c raceHotKeys; it reads 0x20 bytes, so only the first 31 characters go). */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "gamefont.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "settings.h"
#include "modern.h"

static const struct {
    int nmb;
    unsigned cls;
    const char *key;
    unsigned text;
} s_parts[] = {                                         /* 0x56e458 */
    {0x164c, GMR_STT, "staticFrameRect", 0},  {0x164b, GMR_STT, "staticHeader", 0xa92b},
    {0x1644, GMR_EDT, "edit1", 0xa924},       {0x1645, GMR_EDT, "edit2", 0xa925},
    {0x1646, GMR_EDT, "edit3", 0xa926},       {0x1647, GMR_EDT, "edit4", 0xa927},
    {0x1648, GMR_EDT, "edit5", 0xa928},       {0x1649, GMR_EDT, "edit6", 0xa929},
    {0x164a, GMR_EDT, "edit7", 0xa92a}};
#define NPARTS ((int)(sizeof(s_parts) / sizeof(s_parts[0])))

static const struct {
    int nmb;
    const char *key;
} s_msgs[] = {                                          /* 0x56e4f8 */
    {0x1644, "Message1"}, {0x1645, "Message2"}, {0x1646, "Message3"}, {0x1647, "Message4"},
    {0x1648, "Message5"}, {0x1649, "Message6"}, {0x164a, "Message7"}};
#define NMSGS ((int)(sizeof(s_msgs) / sizeof(s_msgs[0])))

static char s_text[0x3c];               /* 0x149f124 / 0x149f160 */

/* @ 0x4bfa60  the places from dlgOPT_CHATMSG (nChars must be there), the entries' title shares and gaps */
static int layout(GMPGROUP *g)
{
    int n, space, i;
    float gap;
    if (!setGetInt("dlgOPT_CHATMSG", "nChars", &n))
        return 0;
    for (i = 0; i < NPARTS; i++) {
        GMPADDR *a = gmpGroupFind(g, s_parts[i].cls, s_parts[i].nmb);
        if (!a || !gmrDialogLayout(a, "dlgOPT_CHATMSG", s_parts[i].key))
            return 0;
        if ((a->id == GMR_EDT || a->id == GMR_ENM) && !gmrDialogEnumLayout(a, "dlgOPT_CHATMSG", s_parts[i].key))
            return 0;
    }
    space = 0;
    setGetInt("dlgOPT_CHATMSG", "editSpace", &space);
    /* pixels of the screen's width; modern: times UiScale (1 = the original), as the menus' other pixel sizes */
    gap = (float)space * g_modern.uiScale / (float)g_screenW;
    for (i = 0; i < NPARTS; i++) {
        GMPADDR *a;
        if (s_parts[i].cls != GMR_EDT)
            continue;
        if (!(a = gmpGroupFind(g, GMR_EDT, s_parts[i].nmb)))
            return 0;
        gmrEditSetGap(a, gap);
    }
    return 1;
}

/* @ 0x4bf970  the messages into the entries */
static int readSettings(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NMSGS; i++) {
        GMPADDR *a = gmpGroupFind(g, GMR_EDT, s_msgs[i].nmb);
        if (!a || !cfgGetStr("ChatMessages", s_msgs[i].key, s_text, sizeof(s_text)))
            return 0;
        gmrEditSetText(a, s_text);
    }
    return 1;
}

/* @ 0x4bf9f0  the entries into the messages */
static int writeSettings(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NMSGS; i++) {
        GMPADDR *a = gmpGroupFind(g, GMR_EDT, s_msgs[i].nmb);
        if (!a)
            return 0;
        gmrEditGetText(a, s_text, sizeof(s_text));
        cfgSetStr("ChatMessages", s_msgs[i].key, s_text);
    }
    return 1;
}

/* @ 0x4bf7d0 */
static int create(GMPGROUP *g)
{
    static const float r[4] = {0.0f, 0.0f, 0.1f, 0.1f};
    int i;
    for (i = 0; i < NPARTS; i++) {
        GMPADDR *a;
        if (s_parts[i].cls == GMR_EDT) {
            a = gmpGroupCreateMember(g, GMR_EDT, s_parts[i].nmb, 0x2006);
            gmpSetRect(a, r);
            if (s_parts[i].text)
                gmrEditSetup(a, (const char *)(UINT_PTR)(s_parts[i].text & 0xffff), NULL, 0.1f, 1, 0);
            else
                gmrEditSetup(a, "", NULL, 0.0f, 1, 0);
            gmrEditSetMax(a, 0x3c);
        } else {
            a = gmpGroupCreateMember(g, GMR_STT, s_parts[i].nmb, 6);
            if (s_parts[i].text)
                gmrStaticSetText(a, s_parts[i].text & 0xffff);
            if (s_parts[i].nmb == 0x164b) {
                gmrStaticSetStyle(a, g_fontSmash26, 0x100001, 0xffffff, 0);
                gmrStaticSetLine(a, 0x400000, 0xffffff);
            } else if (s_parts[i].nmb == 0x164c)
                gmrStaticSetStyle(a, NULL, 0, 0xffffff, 0x10);
        }
    }
    layout(g);
    readSettings(g);
    return 1;
}

/* @ 0x4bf930 */
static void destroy(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NPARTS; i++)
        gmpDestroyAddressPtr(gmpGroupFind(g, s_parts[i].cls, s_parts[i].nmb));
}

/* @ 0x4bf770  the page: 0xe build (then 0x26f fades it in), 0xf write back and remove */
int optChatProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    (void)from;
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
    }
    return 1;
}
