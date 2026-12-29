/* The Options screen's "Visual options" page: cut content of the original brought back ([Restored]
 * VisualOptions=1; research\CUT_CONTENT.md B5; new code, 2026-11-17). Not in the shipped game: its language table
 * still holds the strings of an older per-effect page that no code references (0x27a6 "Visual options", 0x27a7 "SFX
 * effects", 0x27a8 .. 0x27b6 the effects, the older 0x276b "Light", 0x276c "Environment map", 0x276e "Detailer"),
 * while the switches behind them, the configuration's Video/VIDEO_* variables, are still read by the game and set
 * together by the quality switches 0x4acec0 (menuoptvideo.c gmrVideoQuality) from Render quality / SFX quality.
 *
 * The page is built like the Cockpit options page (menuoptcock.c, 0x4c1ae0): `&ENM` rows of No / Yes in one column
 * from y 0.18 (here 0.03 high, 0.0075 apart: the original pages' 1/24 and 1/60 do not fit 16 rows above
 * the screen's bottom buttons), in two groups:
 * the render switches, a caption 0x27a7 "SFX effects" (Smash26 underlined, as the Cockpit page's caption), then
 * the effect switches. Every text is the language table's, so each language has its own; the widgets, fonts, the
 * pad / mouse navigation and the page's fade come from the dialog as on the other pages.
 * Rows (string -> switch; which quality sets it in 0x4acec0):
 *   0x27a8 Use lightmaps      VIDEO_LightMaps   (Render quality >= 1)
 *   0x276b Light              VIDEO_Light       (Render quality >= 1)
 *   0x27b6 CAR_LM_SHADOW      VIDEO_CharLight   (Render quality 2): the light-map tint of the cars and characters
 *                             (lmtint.c, 0x532510 / 0x532e60); the English table has only the raw id there, the
 *                             Hungarian one "Auto lightmap arnyekolas" (car light-map shading)
 *   0x276c Environment map    VIDEO_EnvMap      (Render quality >= 1)
 *   0x276e Detailer           VIDEO_Detailer    (Render quality 2): the environment's detail pass 0x480e50
 *                             (gmscene.c drawDetail)
 *   0x27b2 Enable fog         VIDEO_Fog         (always 1)
 *   0x27b3 Sun & Lens flare   VIDEO_Sun         (always 1): the sun and its flare, 'SUN$' (sunflare.c)
 *   0x27ae Car shadow         VIDEO_CarShadow   (SFX quality >= 1)
 *   0x27ab Dust effect        VIDEO_DustEff     (SFX quality >= 1)
 *   0x27ac Car dirt effect    VIDEO_DirtCarEff  (SFX quality 2)
 *   0x27ad Wheel trace        VIDEO_WheelTrace  (SFX quality 2)
 *   0x27af Water effect       VIDEO_WaterCoast  (Render quality >= 1): the level water's coast (water.c)
 *   0x27b0 Water spray        VIDEO_Stream      (SFX quality >= 1): the streams and the waterfalls' mist
 *   0x27b1 Water trace        VIDEO_WaterTrace  (SFX quality >= 1): the car's spray, wake and waterline
 *   0x27b4 Bullet bursts      VIDEO_Burst       (SFX quality >= 1)
 *   0x27b5 Exhaust gas        VIDEO_ExhaustGas  (SFX quality >= 1)
 * (Water effect / Water spray are matched to the two water switches that have no other row by what they control;
 * the names leave room for doubt. VIDEO_HatchSmokeEff, VIDEO_PeopSole, VIDEO_RoadCarShadow, VIDEO_AnimObj have no
 * string and stay with the qualities.)
 * The quality and the rows: a row changed here sets its switch and the configuration's Video/VIDEO_CustomFx = 1
 * (rebuild only); while it is 1, gmrVideoQuality leaves the switches of these rows alone (at the start, when the
 * Video pages close, in the pause menu), so the choice stays; the qualities keep the values they show. Choosing
 * another Render quality or SFX quality on the Video options page sets VIDEO_CustomFx back to 0: the quality sets
 * every switch again, and this page then shows the new values. All of it is kept in the configuration (the
 * rebuild's Saves\RCCars.crs, cfg.c), never in a player's file. The rows are read when the page is built and
 * written when it goes (as the Cockpit page). */
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "gamefont.h"
#include "gmrdlg.h"
#include "gmrwidget.h"

typedef struct VISROW {
    int id;                         /* the string, also the row's widget id */
    const char *key;                /* Video/<key> */
} VISROW;

static const VISROW s_rows[] = {
    {0x27a8, "VIDEO_LightMaps"}, {0x276b, "VIDEO_Light"}, {0x27b6, "VIDEO_CharLight"}, {0x276c, "VIDEO_EnvMap"},
    {0x276e, "VIDEO_Detailer"}, {0x27b2, "VIDEO_Fog"}, {0x27b3, "VIDEO_Sun"},
    /* 0x27a7 "SFX effects" */
    {0x27ae, "VIDEO_CarShadow"}, {0x27ab, "VIDEO_DustEff"}, {0x27ac, "VIDEO_DirtCarEff"},
    {0x27ad, "VIDEO_WheelTrace"}, {0x27af, "VIDEO_WaterCoast"}, {0x27b0, "VIDEO_Stream"},
    {0x27b1, "VIDEO_WaterTrace"}, {0x27b4, "VIDEO_Burst"}, {0x27b5, "VIDEO_ExhaustGas"}};
#define NROWS ((int)(sizeof(s_rows) / sizeof(s_rows[0])))
#define NRENDER 7                   /* the rows above the caption */
#define ID_CAPTION 0x27a7           /* "SFX effects" (also the caption's widget id) */

#define ROW_H 0.03f
#define ROW_GAP 0.0075f

static int s_read[NROWS];           /* the values the rows were built with (a changed row makes the setting custom) */

/* the switches this page owns (gmrVideoQuality leaves them alone while Video/VIDEO_CustomFx is 1) */
int optVisualOwns(const char *key)
{
    int i;
    for (i = 0; i < NROWS; i++)
        if (!_stricmp(key, s_rows[i].key))
            return 1;
    return 0;
}

static int create(GMPGROUP *g)
{
    float r[4];
    GMPADDR *a;
    int i, v;
    r[0] = 0.14f;
    r[1] = 0.18f;
    r[2] = 0.65f;
    r[3] = r[1] + ROW_H;
    for (i = 0; i < NROWS; i++) {
        if (i == NRENDER) {         /* the caption "SFX effects" */
            float c[4];
            c[0] = r[0];
            c[1] = r[1] + ROW_GAP;
            c[2] = (float)((double)r[0] + (double)0.23125f);
            c[3] = c[1] + ROW_H + 0.007f;
            a = gmpGroupCreateMember(g, GMR_STT, ID_CAPTION, 6);
            gmpSetRect(a, c);
            gmrStaticSetStyle(a, g_fontSmash26, 0x200001, 0xffffff, 2);
            gmrStaticSetLine(a, 0x400000, 0xffffff);
            gmrStaticSetText(a, ID_CAPTION);
            r[1] = c[3] + 2.0f * ROW_GAP;
            r[3] = r[1] + ROW_H;
        }
        if (!(a = gmpGroupCreateMember(g, GMR_ENM, s_rows[i].id, 0x2006)))
            return 0;
        gmpSetRect(a, r);
        gmrEnumSetup(a, (UINT_PTR)(unsigned short)s_rows[i].id, NULL, 0.5f, 1);
        gmrEnumNoYes(a);
        gmrEnumSetValueWidth(a, 0.6f);
        v = 1;                      /* (a missing switch counts as on, as most readers take it) */
        cfgGetInt("Video", s_rows[i].key, &v);
        s_read[i] = v != 0;
        gmrEnumSelect(a, s_read[i], 0);
        r[1] = r[3] + ROW_GAP;
        r[3] = r[1] + ROW_H;
    }
    {   /* rebuild only, a test aid (default off): RCCARSRE_VISTEST=<row's string id in hex>=<0|1> sets that row once
         * as if it had been chosen (written when the page goes) */
        const char *t = getenv("RCCARSRE_VISTEST");
        static int done;
        if (t && !done) {
            int id = (int)strtol(t, NULL, 16);
            const char *eq = strchr(t, '=');
            done = 1;
            if (eq && (a = gmpGroupFind(g, 0, id)) != NULL) {
                gmrEnumSelect(a, atoi(eq + 1) != 0, 0);
                logMsg("Options: RCCARSRE_VISTEST: row 0x%x set to %i", id, atoi(eq + 1) != 0);
            }
        }
    }
    v = 0;
    cfgGetInt("Video", "VIDEO_CustomFx", &v);
    logLevel(5, "Options: Visual options page ([Restored] VisualOptions), custom %i\n", v);
    return 1;
}

/* the rows into the switches; any row changed: Video/VIDEO_CustomFx = 1 */
static void writeSettings(GMPGROUP *g)
{
    int i, changed = 0;
    for (i = 0; i < NROWS; i++) {
        GMPADDR *a = gmpGroupFind(g, 0, s_rows[i].id);
        int v = gmrEnumGetIndex(a) != 0;
        if (!a)
            continue;
        if (v != s_read[i]) {
            changed++;
            logLevel(5, "Options: Visual options: %s %i\n", s_rows[i].key, v);
        }
        cfgSetInt("Video", s_rows[i].key, v);
    }
    if (changed)
        cfgSetInt("Video", "VIDEO_CustomFx", 1);
}

static void destroy(GMPGROUP *g)
{
    int i;
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, ID_CAPTION));
    for (i = 0; i < NROWS; i++)
        gmpDestroyAddressPtr(gmpGroupFind(g, GMR_ENM, s_rows[i].id));
}

/* the page (the Options screen's pageProc, menuopt.c): 0xe build (then 0x26f fades it in), 0xf write and remove */
int optVisualProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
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
