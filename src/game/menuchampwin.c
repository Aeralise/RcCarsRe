/* The championship won: the champion's screen (handler 0x4c14b0 on the dialog procedure 0x4de310, opened by
 * 0x4e0930 instead of the Championship screen after the results page when 0x14a43c8 is set, raceresults.c) and the
 * in-race dialog "Congratulations, %s" (dialog procedure 0x4c1420, pushed by the script opcode 32 `ShowWin` of
 * beach_4.sb's `ChampionshipWin` and popped by opcode 33 `HideWin`, racelogic.c). Read from the disassembly /
 * decompile of 0x4c14b0, 0x4c18a0, 0x4c1a40, 0x4c1aa0, 0x4c1420 and 0x4c1710.
 *
 * The champion's screen: the header "Championship" (0x2743, id 0xe77) with a grey title button (0xe78, not
 * selectable) and Back (0x2713, 0xe79); the player's card (0x4a7030); the player's car turning in `&APV` 0xe7a with
 * the profile's upgrades (0x4aa2c0 with the car's menu instance and camera, 0x4acb20); "Congratulations, <name>"
 * (0xaf34, Smash26, 0xd0d0d0, underlined) and "Congratulation! You win main challenge of the game - ..." (0xaf35,
 * Smash20); the `logoRC_Main` picture at the top right fading in with the screen (0x267: 0.5 s) and out (0x268), as
 * the main menu's (GMP_RENDER_ITEM). Back fades out (0.5 s), then 0x26b: the flag 0x100 of 0x149a710 cleared, the
 * screen popped and Credits (0x4c3f50) pushed.
 * The in-race dialog: the screen dimmed (0x7f000000) under the player's face (`&SHS` 0xe76, the profile's picture,
 * its top 0.6171875), "Congratulations, <name>" (0xaf32, Smash26, underlined) and "You win the championship!"
 * (0xaf33, Smash20), shown over the race with 0x267; everything else is the engine's dialog procedure 0x48eae0. */
#include <string.h>
#include "net.h"
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "tex.h"
#include "gamefont.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "gmrapv.h"
#include "gmr.h"
#include "players.h"
#include "race.h"
#include "carsetup.h"

#define CW_BACK 0xe79
#define CW_APV 0xe7a
#define CW_NAME 0xe7b
#define CW_TEXT 0xe7c
#define WIN_SHS 0xe76
#define WIN_NAME 0xe74
#define WIN_TEXT 0xe75

static TEXTURE *s_logo;                 /* 0x149f4e0 logoRC_Main */
static int s_logoState = -2;            /* 0x149f4e4: 1 fading in, 0 shown, -1 fading out, -2 hidden */
static float s_logoTime;                /* 0x149f4e8 */

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

static void rectOf(const unsigned *u, float *r)
{
    int i;
    for (i = 0; i < 4; i++)
        r[i] = kf(u[i]);
}

/* @ 0x4c18a0 */
static int create(GMPGROUP *g)
{
    static const unsigned apvRect[4] = {0x3eba3d71, 0x3ed9999a, 0x3f5deb86, 0x3f762fca};
    static const unsigned nameRect[4] = {0x3e0f5c29, 0x3ed7e4b1, 0x3f270a3d, 0x3ef40da7};
    static const unsigned textRect[4] = {0x3e0f5c29, 0x3f111111, 0x3ed3851e, 0x3f5bbbbc};
    PLAYER *p = plrGetCurrent();
    int car = gsGetCar();
    GMPADDR *a;
    float r[4];
    gmrDialogHeader(g, 0x2743, 0xe77, 0, 0xe78, 0x2713, CW_BACK);
    gmrPlayerCardCreate(g);                     /* 0x4a7030(g, current, 0) = 0x4a7050 + 0x4a7260 */
    gmrPlayerCardSet(g, p, 0);
    a = gmpGroupCreateMember(g, GMP_FOURCC('&', 'A', 'P', 'V'), CW_APV, 0x1006);
    rectOf(apvRect, r);
    gmpSetRect(a, r);
    if (car >= 0 && car < 3) {                  /* (the original indexes without a check) */
        gmrApvSet(a, g_menuCar[car], g_menuCam[car]);   /* 0x4aa2c0(apv, 0x14ab01c[car], 0x14aaefc[car]) */
        carSetupPlayer(p, car);                 /* 0x4acb20 */
    }
    a = gmpGroupCreateMember(g, GMR_STT, CW_NAME, 6);
    rectOf(nameRect, r);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xd0d0d0u, 0);
    gmrStaticSetText(a, 0xaf34, p ? playerDisplayName(0, p->name) : "");
    gmrStaticSetLine(a, 0x400000, (int)0xffd0d0d0u);
    a = gmpGroupCreateMember(g, GMR_STT, CW_TEXT, 6);
    rectOf(textRect, r);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash20, 1, 0xd0d0d0u, 0);
    gmrStaticSetText(a, 0xaf35);
    s_logo = texFind("logoRC_Main");            /* 0x46e180 */
    return 1;
}

/* @ 0x4c1a40 */
static void destroy(GMPGROUP *g)
{
    gmrPlayerCardDestroy(g);                    /* 0x4a7590 */
    gmpDestroyAddressPtr(gmpGroupFind(g, GMP_FOURCC('&', 'A', 'P', 'V'), CW_APV));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, CW_NAME));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, CW_TEXT));
}

/* @ 0x4c14b0  the champion's screen (on gmrDialogProc 0x4de310) */
int menuChampWinProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static const unsigned logoRect[4] = {0x3f570a3d, 0, 0x3f800000, 0x3e5a740e};       /* 0x56e8e8 */
    GMPGROUP *g = (GMPGROUP *)user;
    unsigned color;
    float r[4];
    (void)param;
    switch (msg) {
    case GMP_TIMER:                             /* the logo's fade */
        if (s_logoState == -1) {
            s_logoTime = s_logoTime - g_gmp.dt;
            if (s_logoTime < 0.0f) {
                s_logoState = -2;
                return 1;
            }
        } else if (s_logoState == 1) {
            s_logoTime = g_gmp.dt + s_logoTime;
            if (0.5f < s_logoTime) {
                s_logoState = 0;
                return 1;
            }
        }
        return 1;
    case GMP_INIT_DIALOG:
        if (!create(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        gmpSetColor(self, 0xffffffffu);
        gmpAnimColor(self, 3, 0, 0xff, 0.5f, 0, 1);
        return 1;
    case GMP_TERM_DIALOG:
        destroy(g);
        return 1;
    case GMP_RENDER_ITEM:
        if (s_logoState == -2)
            return 1;
        if (s_logoState == 0)
            color = 0xffffffffu;
        else {                                  /* __ftol(t / 0.5 * 255) in all four bytes */
            unsigned c = (unsigned)(int)(s_logoTime * 510.0f) & 0xff;
            color = c << 24 | c << 16 | c << 8 | c;
        }
        rectOf(logoRect, r);
        r2dSprite(r, s_logo, color, 4, NULL);
        return 1;
    case GMP_NOTIFY:                            /* @ 0x4c1aa0  Back: fade out, then 0x26b */
        if (from && from->nmb == CW_BACK) {
            gmrDialogTimer(g, 0.5f, 0x268, NULL, 0x26b, NULL);
            return 1;
        }
        return 0;
    case 0x267:
        s_logoTime = 0.0f;
        s_logoState = 1;
        return 1;
    case 0x268:
        s_logoTime = 0.5f;
        s_logoState = -1;
        return 1;
    case 0x26b:                                 /* the screen goes, Credits come */
        g_gameFlags &= ~0x100u;
        gmpPopScreen(g, 1, 1, 1);
        gmpPushScreen(gmrDialogProc, (void *)menuCreditsProc, 6);
        return 0;
    }
    return 1;
}

/* @ 0x4c1710  the in-race dialog's widgets; 0 without a current player */
static int winCreate(GMPGROUP *g)
{
    static const float uv[4] = {0.0f, 0.0f, 1.0f, 0.6171875f};
    static const unsigned faceRect[4] = {0x3e000000, 0x3ed11111, 0x3e933333, 0x3f2b851f};
    static const unsigned nameRect[4] = {0x3e99999a, 0x3ee66666, 0x3f2570a4, 0x3f044444};
    static const unsigned textRect[4] = {0x3e99999a, 0x3f088889, 0x3f2570a4, 0x3f4ccccd};
    PLAYER *p = plrGetCurrent();
    GMPADDR *a;
    float r[4];
    if (!p)
        return 0;
    a = gmpGroupCreateMember(g, GMP_FOURCC('&', 'S', 'H', 'S'), WIN_SHS, 6);
    rectOf(faceRect, r);
    gmpSetRect(a, r);
    gmrShotListSetStrips(a, r, r, 0.0f, 0.0f);
    gmrShotListSetUV(a, uv);
    gmrShotListAddPictures(a, NULL, p->face, 0);        /* the profile's face (+0x114) */
    gmrShotListSelect(a, 0, 0);
    a = gmpGroupCreateMember(g, GMR_STT, WIN_NAME, 6);
    rectOf(nameRect, r);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffffffu, 0);
    gmrStaticSetLine(a, 0x400000, (int)0xffffffffu);
    gmrStaticSetText(a, 0xaf32, playerDisplayName(0, p->name));  /* (modern PlayerName) */
    a = gmpGroupCreateMember(g, GMR_STT, WIN_TEXT, 6);
    rectOf(textRect, r);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash20, 1, 0xffffffffu, 0);
    gmrStaticSetText(a, 0xaf33);
    return 1;
}

/* @ 0x4c1420  the in-race dialog's procedure */
static int winProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static const float full[4] = {0.0f, 0.0f, 1.0f, 1.0f};     /* 0x564830 */
    GMPGROUP *g = (GMPGROUP *)user;
    if (msg == GMP_INIT_DIALOG) {
        if (!winCreate(g))
            return 0;
        gmpGroupBroadcast(g, 0x267, NULL, 0, from);
    } else if (msg == GMP_RENDER) {         /* (drawn before 0x48eae0 turns the fog off, as in the original) */
        r2dRect(full, 0x7f000000u, 4);
        gmpGroupBroadcast(g, 0x265, NULL, 0, g->addr);
    }
    return gmrEngineDialogProc(msg, from, param, g, self);
}

/* the script's opcode 32 ShowWin (0x4e22c2: 0x43fa50(0x4c1420, 0, 0, -1)) */
int champWinShow(void)
{
    GMPGROUP *g = gmpPushScreen(winProc, NULL, 0);
    logLevel(5, "RACE: ShowWin: the championship's dialog %s\n", g ? "pushed" : "failed");
    return g != NULL;
}

/* the script's opcode 33 HideWin (0x4e22d5: the top screen popped, 0x43fb40(0x43fb20(), 1, 1, 1)) */
void champWinHide(void)
{
    gmpPopScreen(gmpGetTopScreen(), 1, 1, 1);
    logLevel(5, "RACE: HideWin\n");
}
