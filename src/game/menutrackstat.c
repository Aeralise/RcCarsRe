/* The "Track stats" page of the Quick race / Ghost race screens (button 0x70d) and of the Championship screen
 * (0x771): the handler 0x4d8160 in the page tables 0x56dcb8 / 0x56e398. Read from the disassembly of 0x4d8160 (the
 * messages), 0x4d82a0 (create), 0x4d8700 (destroy), 0x4d87c0 (the track's texts, the current player's row),
 * 0x4d8910 (GMP_NOTIFY), 0x4d8960 (the records' column and the sort), 0x4d8bf0 (a time cell), 0x4d8c80 (the sort's
 * comparison) and 0x4d8dd0 (the places of Settings\dlgSTAT, table 0x56fda8).
 *
 * The widgets: 0xb54 `&STT` "staticTrackName" (the game system's track's name, Smash26, underlined), 0xb55 `&STT`
 * "staticTrackInfo" (its first description, 0x9c54 + track, Smash20), 0xb56 `&SHS` "shotTrack" (the track's first
 * shot shot_<track>_0, uv 0x56fd68), 0xb59 `&TBL` "tableStat" (selectable: three columns 0.34 / 0.3 / 0.36, header
 * 0.12 high "Player" / the records' title / "Car" in Smash26, a rule under the header and one under the table
 * (0x500000), the row marks (flags2 1); a row 0.1 high per profile, its data the profile: the name (Smash20,
 * underlined 0x400000), the record and the car the record was made with, "n/a" (0x9ea3 / 0x9ea4) for none; the
 * scroll bar 0xb5a, 0.04 wide), 0xb57 `&ENM` "enumStatType" (which record: "Best scores" (0x9ea7, the championship's
 * best prize, only with the game flag 0x100 - the Championship screen), "Best lap", "3 laps", "5 laps", "7 laps";
 * slide 0x40000), 0xb58 `&STT` "staticShowResult" ("Sort results by", Smash26, underlined) and 0xb5b `&STT`
 * "staticClosedInfo" ("Closed", 0x9ea8, when the current player may not race the track). Every frame the "Sort
 * results by" text follows the choice's focus (0x4dede0). A choice fills the record column again and sorts the
 * rows (0x4bcb60 with 0x4d8c80): the prize descending, the times ascending, equal ones by the names (_stricmp). The
 * current player's row is selected and scrolled to the middle when the page opens.
 *
 * The records (PLAYERTRACK of the game system's track): "Best scores" bestLap.time as an integer ("%i", __ftol)
 * below 10000; "Best lap" best; "3 / 5 / 7 laps" races[3] / races[5] / races[7] - each time by 0x49eca0 format 3
 * below 10000; the car column RACEREC.value1 (the car) by its name below 10000. */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gamefont.h"
#include "gameinfo.h"
#include "gmrwidget.h"
#include "gmrdlg.h"
#include "players.h"
#include "race.h"

#define TS_NAME 0xb54
#define TS_INFO 0xb55
#define TS_SHOT 0xb56
#define TS_TYPE 0xb57
#define TS_TYPE_TEXT 0xb58
#define TS_TABLE 0xb59
#define TS_VSB 0xb5a
#define TS_CLOSED 0xb5b

typedef struct TSLAYOUT {           /* 0x10 bytes (0x56fda8) */
    int id;
    unsigned cls;
    const char *key;
    unsigned unused;
} TSLAYOUT;

static const TSLAYOUT s_layout[] = {    /* 0x56fda8 */
    {TS_NAME, GMR_STT, "staticTrackName", 0}, {TS_INFO, GMR_STT, "staticTrackInfo", 0},
    {TS_SHOT, GMR_SHS, "shotTrack", 0}, {TS_TYPE, GMR_ENM, "enumStatType", 0},
    {TS_TYPE_TEXT, GMR_STT, "staticShowResult", 0}, {TS_TABLE, GMR_TBL, "tableStat", 0},
    {TS_CLOSED, GMR_STT, "staticClosedInfo", 0}, {0, 0, NULL, 0}};

static const float s_tableRect[4] = {0.11f, 0.35f, 0.6525f, 0.805f};               /* 0x56fd50 */
static const float s_shotUV[4] = {0.109375f, 0.203125f, 0.890625f, 0.79296875f};    /* 0x56fd68 */
static const struct {
    UINT_PTR title;
    int value;
} s_titles[] = {{0x9ea6, 0}, {0x9e9a, 1}, {0x9e9b, 2}, {0x9e9c, 3}, {0x9e9d, 4}, {0, 0}};   /* 0x56fd78 */

static char s_name[0x400];          /* 0x14aa058 */
static char s_info[0x400];          /* 0x14a9c58 */
static char s_time[0x20];           /* 0x14a9c38 */

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

static GMPADDR *member(GMPGROUP *g, unsigned cls, int id, unsigned flags, const float *r)
{
    GMPADDR *a = gmpGroupCreateMember(g, cls, id, flags);
    gmpSetRect(a, r);
    return a;
}

/* the record of a choice (0: bestLap = the championship's best prize, 1: the best lap, 2 .. 4: the best race of 3 /
 * 5 / 7 laps); NULL for another value (the original keeps its pointer of the row before) */
static RACEREC *record(PLAYER *p, int track, int type)
{
    PLAYERTRACK *t = &p->tracks[track];
    switch (type) {
    case 0:
        return &t->bestLap;                     /* + 0x190 */
    case 1:
        return &t->best;                        /* + 0x164 */
    case 2:
        return &t->races[3];                    /* + 0x240 */
    case 3:
        return &t->races[5];                    /* + 0x298 */
    case 4:
        return &t->races[7];                    /* + 0x2f0 */
    }
    return NULL;
}

/* @ 0x4d8bf0  a time cell (n/a from 10000 s on) */
static int timeCell(GMPADDR *tbl, int row, int col, float t)
{
    if (!tbl || row < 0 || row >= gmrTableRowCount(tbl) || col < 0)
        return 0;
    if (t < 10000.0f)
        gmrTableSetCell(tbl, row, col, g_fontSmash20, 0x210001, 0xffffffffu, 0,
                        (UINT_PTR)timeFormat(t, s_time, 3));
    else
        gmrTableSetCell(tbl, row, col, g_fontSmash20, 0x210001, 0xffffffffu, 0, 0x9ea4);
    return 1;
}

/* @ 0x4d8c80  the sort: the prize descending (as integers), the times ascending, then the names */
static int compare(void *pa, void *pb, int type)
{
    PLAYER *a = (PLAYER *)pa, *b = (PLAYER *)pb;
    int track, ia, ib;
    float fa, fb;
    if (!a || !b)
        return 0;
    track = gsGetTrack();
    switch (type) {
    case 0:
        ib = (int)b->tracks[track].bestLap.time;
        ia = (int)a->tracks[track].bestLap.time;
        if (ia < ib)
            return 1;
        if (ia > ib)
            return -1;
        break;
    case 1:                                     /* fld a; fcomp b (C0: a < b or unordered) */
        fa = a->tracks[track].best.time;
        fb = b->tracks[track].best.time;
        if (!(fa >= fb))
            return -1;
        if (fa > fb)
            return 1;
        break;
    case 2:
    case 3:
    case 4:                                     /* fld a; fld b; fcompp (b against a) */
        fa = record(a, track, type)->time;
        fb = record(b, track, type)->time;
        if (fb > fa)
            return -1;
        if (!(fb >= fa))
            return 1;
        break;
    }
    return _stricmp(a->name, b->name);
}

/* @ 0x4d8960  the record column of every profile for the choice's value and its title; the rows sorted */
static int showRecords(GMPGROUP *g, int type)
{
    GMPADDR *tbl;
    PLAYER *p;
    RACEREC *rec = NULL;
    char car[0x20];
    int track, i, n, row;
    if (!g || !(tbl = gmpGroupFind(g, GMR_TBL, TS_TABLE)))
        return 0;
    track = gsGetTrack();
    for (i = 0; s_titles[i].title; i++)
        if (s_titles[i].value == type) {
            gmrTableSetHeadCell(tbl, 1, g_fontSmash26, 0x110001, 0xffffffffu, 0,
                                (UINT_PTR)crsConvertPtr(s_titles[i].title));
            break;
        }
    for (n = 0; (p = plrGet(n)) != NULL; n++) {
        plrGetCurrent();
        if ((row = gmrTableFindData(tbl, p)) < 0)
            continue;
        if (type == 0) {
            rec = record(p, track, 0);
            if (rec->time < 10000.0f)
                gmrTableSetCell(tbl, row, 1, g_fontSmash20, 0x210001, 0xffffffffu, 0, (UINT_PTR)"%i",
                                (int)rec->time);
            else
                gmrTableSetCell(tbl, row, 1, g_fontSmash20, 0x210001, 0xffffffffu, 0, 0x9ea4);
        } else {
            if (type >= 1 && type <= 4)
                rec = record(p, track, type);
            if (!rec)                           /* (the original reads its pointer of before, here none) */
                continue;
            timeCell(tbl, row, 1, rec->time);
        }
        if (rec->time < 10000.0f)
            carInfo(rec->value1, car, NULL, NULL, NULL, NULL);
        else
            strcpy(car, crsConvertPtr(0x9ea3));
        gmrTableSetCell(tbl, row, 2, g_fontSmash20, 0x210001, 0xffffffffu, 0, (UINT_PTR)car);
    }
    gmrTableSort(tbl, compare, type);
    return 1;
}

/* @ 0x4d87c0  the track's name and description, the records, "Closed", the current player's row selected and in
 * the middle */
static int fill(GMPGROUP *g)
{
    GMPADDR *a, *tbl;
    PLAYER *p;
    int track, row;
    a = gmpGroupFind(g, GMR_STT, TS_NAME);
    track = gsGetTrack();
    s_name[0] = 0;
    s_info[0] = 0;
    trackInfo(track, s_name, NULL, s_info, NULL, NULL);
    gmrStaticSetText(a, (UINT_PTR)s_name);
    gmrStaticSetText(gmpGroupFind(g, GMR_STT, TS_INFO), (UINT_PTR)"%s", s_info);
    a = gmpGroupFind(g, GMR_ENM, TS_TYPE);
    showRecords(g, gmrEnumGetValue(a, gmrEnumGetIndex(a)));
    a = gmpGroupFind(g, GMR_STT, TS_CLOSED);
    p = plrGetCurrent();
    gmrStaticSetText(a, plrTrackOpen(p, track) ? (UINT_PTR)"" : 0x9ea8);
    tbl = gmpGroupFind(g, GMR_TBL, TS_TABLE);
    if (p) {
        if ((row = gmrTableFindData(tbl, p)) >= 0)
            gmrTableSelect(tbl, row);
        if ((row = gmrTableFindData(tbl, p)) >= 0)
            gmrTableSetFirst(tbl, row - gmrTableVisibleRows(tbl) / 2 + 1);
    }
    return 1;
}

/* @ 0x4d8dd0  the places of Settings\dlgSTAT (every widget must be there) */
static int layout(GMPGROUP *g)
{
    const TSLAYOUT *l;
    GMPADDR *a;
    if (!g)
        return 0;
    for (l = s_layout; l->key; l++) {
        if (!(a = gmpGroupFind(g, l->cls, l->id)))
            return 0;
        if (!gmrDialogLayout(a, "dlgSTAT", l->key))
            return 0;
    }
    return 1;
}

/* @ 0x4d82a0  the page's widgets */
static int create(GMPGROUP *g)
{
    const float widths[3] = {kf(0x3eae147b), kf(0x3e99999a), kf(0x3eb851ec)};      /* 0.34, 0.3, 0.36 */
    float r[4];
    char shot[0x20];
    GMPADDR *a;
    PLAYER *p;
    int i;
    r[0] = kf(0x3ec147ae);                      /* 0.3775, 0.08666667, 0.615, 0.33833334 */
    r[1] = kf(0x3db17e4b);
    r[2] = kf(0x3f1d70a4);
    r[3] = kf(0x3ead3a07);
    a = member(g, GMR_SHS, TS_SHOT, 6, r);
    gmrShotListSetStrips(a, r, r, 0.0f, 0.0f);
    gmrShotListSetUV(a, s_shotUV);
    trackShotName(gsGetTrack(), 0, shot);
    gmrShotListAdd(a, NULL, shot, 0);
    gmrShotListSelect(a, 0, 0);
    gmrShotListSetExtTex(a, 1);
    a = member(g, GMR_TBL, TS_TABLE, 0x2006, s_tableRect);
    gmrTableSetup(a, NULL, 3, widths, 0x500000, 1);
    gmrTableSetHeader(a, kf(0x3df5c28f), 0);                       /* 0.12 */
    gmrTableSetHeadCell(a, 0, g_fontSmash26, 0x100001, 0xffffffffu, 0, 0x9e99);
    gmrTableSetHeadCell(a, 1, g_fontSmash26, 0x110001, 0xffffffffu, 0, 0x9e9a);
    gmrTableSetHeadCell(a, 2, g_fontSmash26, 0x110001, 0xffffffffu, 0, 0x9e9e);
    for (i = 0; (p = plrGet(i)) != NULL; i++) {
        gmrTableAddRow(a, kf(0x3dcccccd), p);                       /* 0.1 */
        gmrTableSetCell(a, i, 0, g_fontSmash20, 0x200001, 0xffffffffu, 0x400000, (UINT_PTR)p->name);
        gmrTableSetCell(a, i, 2, g_fontSmash20, 0x210001, 0xffffffffu, 0, 0x9ea3);
    }
    gmrTableAddScrollBar(a, TS_VSB, kf(0x3d23d70a));               /* 0.04 */
    r[0] = kf(0x3e133333);                      /* 0.14375, 0.15333334, 0.3525, 0.195 */
    r[1] = kf(0x3e1d036a);
    r[2] = kf(0x3eb47ae1);
    r[3] = kf(0x3e47ae15);
    a = member(g, GMR_STT, TS_NAME, 6, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffffffu, 0);
    gmrStaticSetLine(a, 0x400000, -1);
    r[1] = kf(0x3e53a06d);                      /* 0.20666667 .. 0.32833335 */
    r[3] = kf(0x3ea81b4e);
    a = member(g, GMR_STT, TS_INFO, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 1, 0xffffffffu, 0);
    r[0] = kf(0x3ecc28f6);                      /* 0.39875, 0.84, 0.60375, 0.8816667 */
    r[1] = kf(0x3f570a3d);
    r[2] = kf(0x3f1a8f5c);
    r[3] = kf(0x3f61b4e8);
    a = member(g, GMR_ENM, TS_TYPE, 0x2006, r);
    gmrEnumSetSlide(a, 0x40000);
    gmrEnumSetup(a, (UINT_PTR)"", NULL, 0.0f, 1);
    if (g_gameFlags & 0x100)
        gmrEnumAdd(a, 0x9ea7, 0);
    gmrEnumAdd(a, 0x9e9f, 1);
    gmrEnumAdd(a, 0x9ea0, 2);
    gmrEnumAdd(a, 0x9ea1, 3);
    gmrEnumAdd(a, 0x9ea2, 4);
    r[0] = kf(0x3e133333);                      /* 0.14375, 0.81666666, 0.37125, 0.85833335 */
    r[1] = kf(0x3f511111);
    r[2] = kf(0x3ebe147b);
    r[3] = kf(0x3f5bbbbc);
    a = member(g, GMR_STT, TS_TYPE_TEXT, 0x2006, r);
    gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffffffu, 0);
    gmrStaticSetText(a, 0x9e98);
    gmrStaticSetLine(a, 0x400000, -1);
    r[0] = kf(0x3e1851ec);                      /* 0.14875, 0.8066667, 0.37375, 0.84833336 */
    r[1] = kf(0x3f4e81b5);
    r[2] = kf(0x3ebf5c29);
    r[3] = kf(0x3f592c60);
    a = member(g, GMR_STT, TS_CLOSED, 6, r);
    gmrStaticSetStyle(a, g_fontSmash20, 0x110001, 0xffffff, 0);
    if (!fill(g))
        return 0;
    layout(g);
    return 1;
}

/* @ 0x4d8700 */
static void destroy(GMPGROUP *g)
{
    static const struct {
        unsigned cls;
        int id;
    } w[] = {{GMR_TBL, TS_TABLE}, {GMP_FOURCC('&', 'V', 'S', 'B'), TS_VSB}, {GMR_ENM, TS_TYPE}, {GMR_STT, TS_NAME},
             {GMR_STT, TS_INFO}, {GMR_SHS, TS_SHOT}, {GMR_STT, TS_TYPE_TEXT}, {GMR_STT, TS_CLOSED}};
    int i;
    GMPADDR *a;
    for (i = 0; i < (int)(sizeof(w) / sizeof(w[0])); i++)
        if ((a = gmpGroupFind(g, w[i].cls, w[i].id)) != NULL)
            gmpDestroyAddressPtr(a);
}

/* @ 0x4d8160 */
int menuTrackStatProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    GMPADDR *a;
    (void)param;
    switch (msg) {
    case GMP_TIMER:
        gmrDialogLinkColor(g, TS_TYPE, TS_TYPE_TEXT);
        return 1;
    case GMP_INIT_DIALOG:
        if (!create(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:                       /* (0x5098d0: the shared "return 1", nothing) */
        destroy(g);
        return 1;
    case GMP_NOTIFY:                            /* @ 0x4d8910  another record chosen */
        if (from && from->nmb == TS_TYPE) {
            a = gmpGroupFind(g, GMR_ENM, TS_TYPE);
            showRecords(g, gmrEnumGetValue(a, gmrEnumGetIndex(a)));
        }
        return 1;
    }
    return 1;
}
