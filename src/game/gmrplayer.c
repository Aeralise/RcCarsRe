/* The player card of the menus (0x4a7050 - 0x4a7700): the player's face (a `&SHS` list of one picture) with the
 * name, rank / car / time and score / money texts beside it. A screen makes one with gmrPlayerCardCreate (up to
 * 20 stacked, ids 0xc1c + 4n ..), fills it with gmrPlayerCardSet and places it by Settings\dlgPLRSCOMM.ini. */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gamefont.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "players.h"
#include "gameinfo.h"

typedef struct CARDIDS {            /* 0x149da0c, 16 bytes each */
    int face, name, info, cash;
} CARDIDS;

static CARDIDS s_cards[20];
static int s_nCards;                /* 0x149e00c */

static char s_money[0x20];          /* 0x149df4c */
static char s_time[0x20];           /* 0x149df6c */
static char s_car[0x80];            /* 0x149d888 */
static const char *s_rank;          /* 0x149da08 */
static char s_name[0x80];           /* 0x149df8c */
static char s_info[0x400];          /* 0x149db4c */
static char s_cash[0x80];           /* 0x149d908 */

/* @ 0x4a7050  the next card's widgets */
int gmrPlayerCardCreate(GMPGROUP *g)
{
    static const float uv[4] = {0.0f, 0.0f, 1.0f, 0.6171875f};
    float r[4];
    GMPADDR *a;
    int n = 0;
    if (!g)
        return 0;
    while (n < 20 && s_cards[n].face)
        n++;
    if (s_nCards != n || n >= 20)
        return 0;
    r[0] = 0.125f, r[1] = 0.1316667f, r[2] = 0.2875f, r[3] = 0.3933333f;
    s_cards[n].face = 0xc1c + n * 4;
    a = gmpGroupCreateMember(g, GMR_SHS, s_cards[n].face, 6);
    gmpSetRect(a, r);
    gmrShotListSetStrips(a, r, r, 0.0f, 0.0f);
    gmrShotListSetUV(a, uv);
    r[0] = 0.3f, r[1] = 0.1166667f, r[2] = 0.645f, r[3] = 0.1833333f;
    s_cards[n].name = 0xc1d + n * 4;
    a = gmpGroupCreateMember(g, GMR_STT, s_cards[n].name, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 0);
    gmrStaticSetLine(a, 0x400000, 0xffffff);
    r[1] = 0.2f, r[3] = 0.4666667f;
    s_cards[n].info = 0xc1e + n * 4;
    a = gmpGroupCreateMember(g, GMR_STT, s_cards[n].info, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash20, 1, 0xffffff, 0);
    s_cards[n].cash = 0xc1f + n * 4;
    a = gmpGroupCreateMember(g, GMR_STT, s_cards[n].cash, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x220001, 0xffffff, 0);
    gmrStaticSetLine(a, 0x100000, (int)0xffffffff);
    s_nCards++;
    return 1;
}

/* @ 0x4a7590  the last card's widgets go */
int gmrPlayerCardDestroy(GMPGROUP *g)
{
    int n = s_nCards - 1;
    GMPADDR *a;
    if (n < 0 || n >= 20)
        return 0;
    if ((a = gmpGroupFind(g, GMR_SHS, s_cards[n].face)) != NULL)
        gmpDestroyAddressPtr(a);
    if ((a = gmpGroupFind(g, GMR_STT, s_cards[n].name)) != NULL)
        gmpDestroyAddressPtr(a);
    if ((a = gmpGroupFind(g, GMR_STT, s_cards[n].info)) != NULL)
        gmpDestroyAddressPtr(a);
    if ((a = gmpGroupFind(g, GMR_STT, s_cards[n].cash)) != NULL)
        gmpDestroyAddressPtr(a);
    memset(&s_cards[n], 0, sizeof(s_cards[n]));
    s_nCards--;
    return 1;
}

/* @ 0x4a7680  the last card placed by Settings\dlgPLRSCOMM.ini */
int gmrPlayerCardLayout(GMPGROUP *g)
{
    static const struct { int id; unsigned cls; const char *key; } parts[4] = {
        {0xc1c, GMR_SHS, "shotFace"}, {0xc1d, GMR_STT, "staticName"}, {0xc1e, GMR_STT, "staticInfo"},
        {0xc1f, GMR_STT, "staticCash"}};
    int i;
    for (i = 0; i < 4; i++) {
        GMPADDR *a = gmpGroupFind(g, parts[i].cls, parts[i].id + s_nCards * 4 - 4);
        if (a && !gmrDialogLayout(a, "dlgPLRSCOMM", parts[i].key))
            return 0;
    }
    return 1;
}

/* @ 0x4a7280  the last card shows player p: the face; "<0xa284> <name>" (greeting) or the name; rank, car and
 * time; score and money (big: money too) */
static int cardSet(GMPGROUP *g, PLAYER *p, int greeting, int big)
{
    static const float uv[4] = {0.0f, 0.0f, 1.0f, 0.6171875f};
    GMPADDR *a, *info;
    int n = s_nCards;
    if (!p || n < 1)
        return 0;
    a = gmpGroupFind(g, GMR_SHS, s_cards[n - 1].face);
    if (!a)
        return 0;
    gmrShotListClear(a);
    gmrShotListSetUV(a, uv);
    gmrShotListAddPictures(a, NULL, p->face, 0);
    gmrShotListSelect(a, 0, 0);
    info = gmpGroupFind(g, GMR_STT, s_cards[n - 1].info);
    if (!info)
        return 0;
    moneyText((float)p->points, s_money, sizeof(s_money));
    timeFormat(p->time, s_time, 2);
    s_car[0] = 0;
    carInfo(gsGetCar(), s_car, NULL, NULL, NULL, NULL);
    s_rank = plrRankName(p);
    s_name[0] = 0;
    if (greeting)
        sprintf(s_name, "%s %s", crsConvertPtr(0xa284), p->name);
    else
        sprintf(s_name, "%s", p->name);
    sprintf(s_info, "%s: %s\n%s: %s\n%s: %s", crsConvertPtr(0xa286), s_rank, crsConvertPtr(0xa287), s_car,
            crsConvertPtr(0xa283), s_time);
    if (big)
        sprintf(s_cash, "%s: %i  %s: %s", crsConvertPtr(0xa281), p->score, crsConvertPtr(0xa280), s_money);
    else
        sprintf(s_cash, "%s: %i", crsConvertPtr(0xa281), p->score);
    gmrStaticSetText(info, (UINT_PTR)s_info);
    a = gmpGroupFind(g, GMR_STT, s_cards[n - 1].cash);
    if (!a)
        return 0;
    gmrStaticSetStyle(a, g_fontSmash26, big ? 0x220001 : 0x200001, 0xffffff, 0);
    gmrStaticSetText(a, (UINT_PTR)s_cash);
    a = gmpGroupFind(g, GMR_STT, s_cards[n - 1].name);
    if (!a)
        return 0;
    gmrStaticSetText(a, (UINT_PTR)s_name);
    gmrPlayerCardLayout(g);
    return 1;
}

/* @ 0x4a7260 */
int gmrPlayerCardSet(GMPGROUP *g, PLAYER *p, int greeting)
{
    return cardSet(g, p, greeting, 1);
}

/* @ 0x4a7280 (called directly by the Multiplayer screen 0x4cdda0 with greeting 0, big 0) */
int gmrPlayerCardShow(GMPGROUP *g, PLAYER *p, int greeting, int big)
{
    return cardSet(g, p, greeting, big);
}
