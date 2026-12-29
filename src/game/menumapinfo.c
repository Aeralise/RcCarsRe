/* The "Map and info" page of the Quick race / Ghost race screens (button 0x70c) and of the Championship screen
 * (0x770): the handler 0x4cab20 in the page tables 0x56dcb8 / 0x56e398. Read from the disassembly of 0x4cab20 (the
 * messages), 0x4cacc0 (create), 0x4cb090 (destroy), 0x4cb180 (the track choice filled), 0x4cb250 (the choice to the
 * game system), 0x4cb2b0 (GMP_NOTIFY), 0x4cb3b0 (the chosen track shown), 0x4cb5e0 (the chosen shot) and 0x4cb640
 * (the places of Settings\dlgMAPINFO, table 0x56f140).
 *
 * The widgets (outside the network modes 7 / 8):
 *  - 0x834 `&SHS` "shotList": the track's five shots (shot_<track>_0 .. 4, uv 0x56f130, the game's textures) with
 *    the thumbnail strips left and right of it (shotListBoundL / R / Up / Dn, shotListSpace, thumbnails 0.1275 wide);
 *  - 0x835 `&ENM` "enumShot": a choice per shot (no texts, only the arrows): the shot shown above;
 *  - 0x836 `&STT` "staticShortListText": "Screenshots" (0xa0f0, Smash26, underlined, selectable as in the original);
 *  - 0x837 `&STT` "staticTrackInfo": the track's second description (0x9c5e + track, Smash20);
 *  - 0x839 `&SHS` "shotTrackView": the track's map (shot_<track>_L), its laid-out rectangle moved up / left by
 *    0.125 / 0.1666667;
 *  - 0x838 `&ENM` "shotTrackEnum": the tracks by name (40000 + i), the game system's track; a change notifies after
 *    its scroll (0x4b5fa0 1) and shows that track;
 *  - 0x83a `&STT` "staticClosedInfo": "Closed" (0xa0f1) when the current player may not race the track.
 * Every frame (GMP_TIMER) the texts follow the focus (0x4dede0: 0x838 -> 0x837 / 0x83a, 0x835 -> 0x836). The track
 * goes to the game system at each change (0x4cb3b0, with 0x279 to the screen for its Race button) and at the close.
 *
 * Interim: the network modes 7 / 8 (the chat 0x83b `&CHA` and the edit 0x83c `&EDT` "editChat" instead of the shot
 * list, the network track 0x4a8100 / 0x4a8130, the 0x400 / 0x3e9 messages, the chat line 0x4cb2b0 sends) are not
 * rebuilt: in those modes the page logs and makes only the mode-independent widgets (no rebuilt screen opens it
 * there yet). */
#include "gmnet.h"
#include "gm.h"
#include "gmp.h"
#include "gamefont.h"
#include "gameinfo.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "settings.h"
#include "players.h"
#include "race.h"

#define MI_SHOTS 0x834
#define MI_SHOT_ENUM 0x835
#define MI_SHOTS_TEXT 0x836
#define MI_INFO 0x837
#define MI_TRACK 0x838
#define MI_MAP 0x839
#define MI_CLOSED 0x83a
#define MI_CHAT 0x83b
#define MI_EDIT 0x83c

typedef struct MILAYOUT {           /* 0x10 bytes (0x56f140) */
    int id;
    unsigned cls;
    const char *key;
    unsigned unused;
} MILAYOUT;

static const MILAYOUT s_layout[] = {    /* 0x56f140 */
    {MI_SHOTS, GMR_SHS, "shotList", 0}, {MI_SHOT_ENUM, GMR_ENM, "enumShot", 0},
    {MI_SHOTS_TEXT, GMR_STT, "staticShortListText", 0}, {MI_INFO, GMR_STT, "staticTrackInfo", 0},
    {MI_MAP, GMR_SHS, "shotTrackView", 0}, {MI_TRACK, GMR_ENM, "shotTrackEnum", 0},
    {MI_CLOSED, GMR_STT, "staticClosedInfo", 0}, {MI_CHAT, GMP_FOURCC('&', 'C', 'H', 'A'), "chat", 0},
    {MI_EDIT, GMR_EDT, "editChat", 0}, {0, 0, NULL, 0}};

static const float s_shotUV[4] = {0.109375f, 0.203125f, 0.890625f, 0.79296875f};    /* 0x56f130 */

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

static int netMode(int mode)
{
    return mode == 7 || mode == 8;
}

static GMPADDR *member(GMPGROUP *g, unsigned cls, int id, unsigned flags, const float *r)
{
    GMPADDR *a = gmpGroupCreateMember(g, cls, id, flags);
    gmpSetRect(a, r);
    return a;
}

/* an int of the Settings file as the original converts it (fild of the unsigned value, fmul by a float constant,
 * fstp) */
static int setScaled(const char *key, unsigned scale, float *out)
{
    int v;
    if (!setGetInt("dlgMAPINFO", key, &v))
        return 0;
    *out = (float)((double)(unsigned)v * (double)kf(scale));
    return 1;
}

/* @ 0x4cb640  the places of Settings\dlgMAPINFO (the map's rectangle moved, the shot list's strips) */
static int layout(GMPGROUP *g)
{
    const MILAYOUT *l;
    GMPADDR *a;
    float r[4], left[4], right[4], sp;
    for (l = s_layout; l->key; l++) {
        if (!(a = gmpGroupFind(g, l->cls, l->id)))
            continue;
        if (!gmrDialogLayout(a, "dlgMAPINFO", l->key))
            return 0;
        if (l->id == MI_MAP) {
            gmpGetRect(a, r);
            r[0] = (float)((double)r[0] - (double)kf(0x3e000000));     /* 0x55446c 0.125 */
            r[2] = (float)((double)r[2] - (double)kf(0x3e000000));
            r[1] = (float)((double)r[1] - (double)kf(0x3e2aaaab));     /* 0x5548c4 0.1666667 */
            r[3] = (float)((double)r[3] - (double)kf(0x3e2aaaab));
            gmpSetRect(a, r);
        }
    }
    if ((a = gmpGroupFind(g, GMR_SHS, MI_SHOTS)) != NULL) {
        gmpGetRect(a, r);
        if (!setScaled("shotListBoundL", 0x3aa3d70a, &left[0]))        /* 0x5547c0 0.00125 = 1 / 800 */
            return 0;
        if (!setScaled("shotListBoundR", 0x3aa3d70a, &right[2]))
            return 0;
        if (!setScaled("shotListBoundUp", 0x3ada740e, &left[1]))       /* 0x554754 1 / 600 */
            return 0;
        right[1] = left[1];
        if (!setScaled("shotListBoundDn", 0x3ada740e, &left[3]))
            return 0;
        right[3] = left[3];
        if (!setScaled("shotListSpace", 0x3aa3d70a, &sp))
            return 0;
        left[2] = (float)((double)r[0] - (double)sp);
        right[0] = (float)((double)sp + (double)r[2]);
        gmrShotListSetStrips(a, left, right, kf(0x3e028f5c), sp);
    }
    if (!netMode(gsGetMode()))
        return 1;
    /* (the network modes: "chat" and "editChat" with its title share; not rebuilt, see the file header) */
    return 0;
}

/* @ 0x4cb3b0  the chosen track: its shots and their choices (outside the network modes), "Closed", its map, its
 * description; the track to the game system (the screen's Race button follows through 0x279) */
static void trackChanged(GMPGROUP *g, int first)
{
    char shot[0x20], name[0x20], text[0x100];
    int mode = gsGetMode(), track, n = 0, i;
    GMPADDR *shots, *choice, *a;
    (void)first;
    track = gmrEnumGetIndex(gmpGroupFind(g, GMR_ENM, MI_TRACK));
    if (netMode(mode)) {
        /* (0x4cb4e0: a change of the network track is broadcast with 0x400; not rebuilt) */
        logLevel(2, "Map and info: the network track change is not rebuilt\n");
    } else {
        shots = gmpGroupFind(g, GMR_SHS, MI_SHOTS);
        choice = gmpGroupFind(g, GMR_ENM, MI_SHOT_ENUM);
        gmrShotListClear(shots);
        gmrEnumClear(choice);
        n = trackShotName(track, 0, NULL);
        for (i = 0; i < n; i++) {
            trackShotName(track, i, shot);
            gmrShotListAdd(shots, NULL, shot, i);
            gmrEnumAdd(choice, (UINT_PTR)"", 0);
        }
        gmrShotListSelect(shots, 0, 0);
        gmrEnumSelect(choice, 0, 0);
        a = gmpGroupFind(g, GMR_STT, MI_CLOSED);
        gmrStaticSetText(a, plrTrackOpen(plrGetCurrent(), track) ? (UINT_PTR)"" : 0xa0f1);
    }
    /* (the map's value: esi after the loop, the shot count) */
    a = gmpGroupFind(g, GMR_SHS, MI_MAP);
    gmrShotListClear(a);
    trackShotName(track, -1, shot);
    gmrShotListAdd(a, NULL, shot, n);
    gmrShotListSelect(a, 0, 0);
    trackInfo(track, name, NULL, NULL, text, NULL);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, MI_INFO), (UINT_PTR)text);
    if (mode == 7) {                    /* the host: the session's track (0x4a8100) */
        gmRaceNetSetTrack(track);
        return;
    }
    if (mode != 8) {
        gsSetTrack(track);
        gmpGroupBroadcast(g, 0x279, NULL, 0, NULL);
    }
}

/* @ 0x4cb180  the tracks' names into the track choice, the game system's track chosen, shown */
static int fillTracks(GMPGROUP *g)
{
    char name[0x20];
    int mode = gsGetMode(), i;
    GMPADDR *a = gmpGroupFind(g, GMR_ENM, MI_TRACK);
    for (i = 0; i < 10; i++) {
        trackInfo(i, name, NULL, NULL, NULL, NULL);
        gmrEnumAdd(a, (UINT_PTR)name, i);
    }
    if (netMode(mode))                          /* (0x4a8130 and the chat's set-up 0x4ad950: not rebuilt) */
        logLevel(2, "Map and info: the network track / chat are not rebuilt\n");
    else
        gmrEnumSelect(a, gsGetTrack(), 0);
    trackChanged(g, 1);
    return 1;
}

/* @ 0x4cacc0  the page's widgets */
static void create(GMPGROUP *g)
{
    float r[4], left[4], right[4];
    int mode = gsGetMode();
    GMPADDR *a;
    if (netMode(mode)) {
        /* (0x4cae77: the chat 0x83b and the edit 0x83c "editChat" with the ">" prompt: not rebuilt) */
        logMsg("Map and info: the network page (chat 0x83b, edit 0x83c) is not rebuilt");
    } else {
        r[0] = kf(0x3ee00000);                  /* 0.4375, 0.645, 0.68625, 0.8983333 */
        r[1] = kf(0x3f251eb8);
        r[2] = kf(0x3f2fae14);
        r[3] = kf(0x3f65f92c);
        a = member(g, GMR_SHS, MI_SHOTS, 6, r);
        gmrShotListSetUV(a, s_shotUV);
        gmrShotListSetExtTex(a, 1);
        left[0] = kf(0x3d000000);
        left[1] = kf(0x3f2b851f);
        left[2] = (float)((double)r[0] - (double)kf(0x3bcccccd));      /* 0x5548c0 0.00625 */
        left[3] = kf(0x3f4bf259);
        right[0] = (float)((double)r[2] + (double)kf(0x3bcccccd));
        right[1] = kf(0x3f2b851f);
        right[2] = kf(0x3f400000);
        right[3] = kf(0x3f4bf259);
        gmrShotListSetStrips(a, left, right, kf(0x3e028f5c), kf(0x3bcccccd));
        r[0] = kf(0x3ec7ae14);
        r[1] = kf(0x3f52c5f9);
        r[2] = kf(0x3f3ae148);
        r[3] = kf(0x3f61b4e8);
        a = member(g, GMR_ENM, MI_SHOT_ENUM, 0x2006, r);
        gmrEnumSetup(a, (UINT_PTR)"", NULL, 0.0f, 1);
        gmrEnumSetSlide(a, 0);
        r[0] = kf(0x3e1851ec);
        r[1] = kf(0x3f4e81b5);
        r[2] = kf(0x3ebf5c29);
        r[3] = kf(0x3f592c60);
        a = member(g, GMR_STT, MI_SHOTS_TEXT, 0x2006, r);
        gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 2);
        gmrStaticSetText(a, 0xa0f0);
        gmrStaticSetLine(a, 0x400000, -1);
    }
    r[0] = kf(0x3ef9999a);
    r[1] = kf(0x3eab851f);
    r[2] = kf(0x3f2e6666);
    r[3] = kf(0x3f1851ec);
    a = member(g, GMR_STT, MI_INFO, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 3, 0xd0d0d0, 2);
    r[0] = kf(0xbd3d70a4);
    r[1] = kf(0xbcb17e4b);
    r[2] = kf(0x3f180000);
    r[3] = kf(0x3f54e81c);
    a = member(g, GMR_SHS, MI_MAP, 6, r);
    gmrShotListSetStrips(a, r, r, 0.0f, 0.0f);
    r[0] = kf(0x3ef00000);
    r[1] = kf(0x3e792c60);
    r[2] = kf(0x3f28a3d7);
    r[3] = kf(0x3e91eb85);
    a = member(g, GMR_ENM, MI_TRACK, 0x2006, r);
    gmrEnumSetup(a, (UINT_PTR)"", NULL, 0.0f, 1);
    gmrEnumSetSlide(a, 0);
    gmrEnumSetNotifyAfter(a, 1);
    if (mode == 8)
        gmpGroupSetSelectable(g, a, 0);
    r[0] = kf(0x3e1851ec);
    r[1] = kf(0x3f4e81b5);
    r[2] = kf(0x3ebf5c29);
    r[3] = kf(0x3f592c60);
    a = member(g, GMR_STT, MI_CLOSED, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 0x30001, 0xffffff, 0);
    layout(g);
    fillTracks(g);
}

/* @ 0x4cb250  the chosen track to the game system (mode 7: the network's, not rebuilt; mode 8: none) */
static void storeTrack(GMPGROUP *g)
{
    int mode = gsGetMode();
    GMPADDR *a = gmpGroupFind(g, GMR_ENM, MI_TRACK);
    if (mode != 7 && mode != 8)
        gsSetTrack(gmrEnumGetIndex(a));
}

/* @ 0x4cb090 */
static void destroy(GMPGROUP *g)
{
    static const struct {
        unsigned cls;
        int id;
    } w[] = {{GMR_SHS, MI_SHOTS}, {GMR_ENM, MI_SHOT_ENUM}, {GMR_STT, MI_SHOTS_TEXT}, {GMR_STT, MI_INFO},
             {GMR_SHS, MI_MAP}, {GMR_ENM, MI_TRACK}, {GMR_STT, MI_CLOSED}};
    int i;
    GMPADDR *a;
    for (i = 0; i < (int)(sizeof(w) / sizeof(w[0])); i++)
        if ((a = gmpGroupFind(g, w[i].cls, w[i].id)) != NULL)
            gmpDestroyAddressPtr(a);
}

/* @ 0x4cb5e0  the shot chosen below the shot list is shown (sliding) */
static void shotChanged(GMPGROUP *g)
{
    int mode = gsGetMode();
    if (mode != 7 && mode != 8)
        gmrShotListSelect(gmpGroupFind(g, GMR_SHS, MI_SHOTS),
                          gmrEnumGetIndex(gmpGroupFind(g, GMR_ENM, MI_SHOT_ENUM)), 1);
}

/* @ 0x4cab20 */
int menuMapInfoProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    int id;
    (void)param;
    switch (msg) {
    case GMP_TIMER:
        gmrDialogLinkColor(g, MI_TRACK, MI_INFO);
        gmrDialogLinkColor(g, MI_TRACK, MI_CLOSED);
        gmrDialogLinkColor(g, MI_SHOT_ENUM, MI_SHOTS_TEXT);
        return 1;
    case GMP_INIT_DIALOG:
        create(g);
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        if (gsGetMode() == 7)                   /* 0x440420(group, 0x400): the lobby's pending announcements */
            gmpSendMsg(g->addr, 0x400, NULL, g->addr);
        storeTrack(g);
        destroy(g);
        return 1;
    case GMP_NOTIFY:                            /* @ 0x4cb2b0 */
        id = from ? from->nmb : 0;
        if (id == MI_SHOT_ENUM)
            shotChanged(g);
        else if (id == MI_TRACK)
            trackChanged(g, 0);
        return 1;
    }
    return 1;
}
