/* The Options screen's "Sound FX" page (handler 0x4d77b0): table 0x56fce0 of the Sound settings and their widgets -
 * Use sound (`&ENM` 0x27d9 Off / On, Sound/Use_Sound), Sound quality (0x27dd Low / Medium / High, SoundQuality),
 * Sound volume (`&SLD` 0x27db 0 .. 100, SoundVolume), Background sound (0x27df, Use_BkSound), Background volume
 * (0x27e0, SoundBkVolume), Music style (0x27e1 Rock 0 / Techno 1 / Both -1, Snd_Style) and after an empty row the
 * Master volume (`&SLD` 0x27da: the primary buffer's volume, not a setting); the rows 1/24 high, 1/60 apart, from
 * the top 0.2 (0x4d7a30). Volumes and the music style act at once (0x495a60, 0x4934c0, 0x4863c0, 0x486230); the
 * settings are written and applied (0x4836e0) when Use sound / Background sound change and when the page goes. Without
 * the sound driver (SND_Init 0) / the music (SNDMP_Init 0) their rows are not selectable (0x4d7fe0 / 0x4d8060). */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "gamefont.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "snd.h"
#include "music.h"
#include "modern.h"

static const struct {
    const char *key;
    int id;
} s_rows[] = {                                          /* 0x56fce0 */
    {"Use_Sound", 0x27d9}, {"SoundQuality", 0x27dd}, {"SoundVolume", 0x27db}, {"Use_BkSound", 0x27df},
    {"SoundBkVolume", 0x27e0}, {"Snd_Style", 0x27e1}, {"", 0x27da}};
#define NROWS ((int)(sizeof(s_rows) / sizeof(s_rows[0])))

static float s_line[4];             /* 0x14a9c30 / 0x14a9c34 / 0x14a9c28 / 0x14a9c2c: x0, y0, x1, y1 */

static int isSlider(int id)
{
    return id == 0x27da || id == 0x27db || id == 0x27e0;
}

static GMPADDR *row(GMPGROUP *g, int id)
{
    return gmpGroupFind(g, 0, id);
}

/* @ 0x4d7fe0  the effects' rows only with the driver (SND_Init) and Use sound */
static void effectsRows(GMPGROUP *g)
{
    int init = 1, on;
    GMPADDR *a = row(g, 0x27d9);
    cfgGetInt(NULL, "SND_Init", &init);
    on = gmrEnumGetIndex(a);
    if (!init) {
        gmpGroupSetSelectable(g, a, 0);
        on = 0;
    }
    gmpGroupSetSelectable(g, row(g, 0x27dd), on);
    gmpGroupSetSelectable(g, row(g, 0x27db), on);
}

/* @ 0x4d8060  the music's rows only with SNDMP_Init and Background sound */
static void musicRows(GMPGROUP *g)
{
    int init = 1, on;
    GMPADDR *a = row(g, 0x27df);
    cfgGetInt(NULL, "SNDMP_Init", &init);
    on = gmrEnumGetIndex(a);
    if (!init) {
        gmpGroupSetSelectable(g, a, 0);
        on = 0;
    }
    gmpGroupSetSelectable(g, row(g, 0x27e0), on);
    gmpGroupSetSelectable(g, row(g, 0x27e1), on);
}

/* @ 0x4d7f20  the widgets into Sound/..., then applied (0x4836e0) */
static void writeSettings(GMPGROUP *g)
{
    int i, v;
    for (i = 0; i < NROWS; i++) {
        GMPADDR *a = row(g, s_rows[i].id);
        if (s_rows[i].id == 0x27da)
            continue;
        if (isSlider(s_rows[i].id))
            v = gmrSliderGet(a);
        else if (s_rows[i].id == 0x27e1)
            v = gmrEnumGetValue(a, gmrEnumGetIndex(a));
        else
            v = gmrEnumGetIndex(a);
        cfgSetInt("Sound", s_rows[i].key, v);
    }
    soundSettings();
}

/* @ 0x4d7df0  the settings into the widgets; the master volume from the primary buffer (dB * 5 + 100), its row not
 * selectable when that cannot be read */
static void readSettings(GMPGROUP *g)
{
    float dB;
    GMPADDR *m;
    int i, v;
    for (i = 0; i < NROWS; i++) {
        GMPADDR *a;
        if (!s_rows[i].key[0])
            continue;
        a = row(g, s_rows[i].id);
        v = 0;
        cfgGetInt("Sound", s_rows[i].key, &v);
        if (s_rows[i].id == 0x27db || s_rows[i].id == 0x27e0)
            gmrSliderSet(a, v);
        else if (s_rows[i].id == 0x27e1)
            gmrEnumSelectValue(a, v, 0);
        else
            gmrEnumSelect(a, v, 0);
    }
    effectsRows(g);
    musicRows(g);
    m = row(g, 0x27da);
    if (sndPrimaryGetVolume(&dB))
        gmrSliderSet(m, (int)((double)dB * 5.0 + 100.0));  /* x87 then _ftol */
    else
        gmpGroupSetSelectable(g, m, 0);
}

/* an enum row: the title at half the width, the value 0.4 .. (0.65 of the rest) */
static void enumRow(GMPADDR *e, int id)
{
    gmrEnumSetup(e, (UINT_PTR)(unsigned short)id, NULL, 0.5f, 1);
    gmrEnumSetup(e, 0, NULL, 0.4f, 1);
    gmrEnumSetValueWidth(e, 0.65f);
}

/* @ 0x4d7a30 */
static int create(GMPGROUP *g)
{
    static const union {
        unsigned u;
        float f;
    } k016 = {0x3c888889}, k041 = {0x3d2aaaab};
    float r[4];
    double t;
    int i;
    r[0] = 0.14625f;
    r[1] = 0.2f;
    r[2] = 0.67125f;
    r[3] = 0.24166668f;
    for (i = 0; i < NROWS; i++) {
        int id = s_rows[i].id;
        GMPADDR *a;
        if (id == 0x27da) {                         /* an empty static row first */
            t = (double)r[3] + (double)k016.f;
            r[1] = (float)t;
            r[3] = (float)(t + (double)k041.f);
            a = gmpGroupCreateMember(g, GMR_STT, 0x27e4, 6);
            gmrStaticSetStyle(a, g_fontSmash20, 1, 0xd0d0d0, 0);
            gmpSetRect(a, r);
            t = (double)r[3] + (double)k016.f;
            r[1] = (float)t;
            r[3] = (float)(t + (double)k041.f);
        }
        if (isSlider(id)) {
            if (!(a = gmpGroupCreateMember(g, GMR_SLD, id, 0x2006)))
                return 0;
            gmpSetRect(a, r);
            gmrSliderSetup(a, (UINT_PTR)(unsigned short)id, NULL, 0.5f);
            gmrSliderSetup(a, 0, NULL, 0.4f);
            gmrSliderSetRange(a, 0, 100, 10);
        } else {
            if (!(a = gmpGroupCreateMember(g, GMR_ENM, id, 0x2006)))
                return 0;
            gmpSetRect(a, r);
            enumRow(a, id);
            if (id == 0x27dd) {
                gmrEnumAdd(a, 0x19, 0);             /* Low, Medium, High (values 0, 1, 1: the index is kept) */
                gmrEnumAdd(a, 0x1a, 1);
                gmrEnumAdd(a, 0x1b, 1);
            } else if (id == 0x27e1) {
                gmrEnumAdd(a, 0x27e2, 0);           /* Rock, Techno, Both */
                gmrEnumAdd(a, 0x27e3, 1);
                gmrEnumAdd(a, 0x27e4, -1);
            } else
                gmrEnumOffOn(a);
        }
        t = (double)r[3] + (double)k016.f;
        r[1] = (float)t;
        r[3] = (float)(t + (double)k041.f);
    }
    /* @ 0x4d80e0  the line: Settings\dlgSOUND lineX0 / Y0 / X1 / Y1 read as floats (0x404950). Interim: these are int
     * sliders in the shipped file, which 0x404950 refuses (its type check 0x40497e, as src\core\settings.c notes), so
     * the original keeps 0 and its rule has no length; the rebuild keeps 0 too. */
    memset(s_line, 0, sizeof(s_line));
    readSettings(g);
    return 1;
}

/* @ 0x4d7d70 */
static void destroy(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NROWS; i++)
        gmpDestroyAddressPtr(gmpGroupFind(g, isSlider(s_rows[i].id) ? GMR_SLD : GMR_ENM, s_rows[i].id));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, 0x27e4));
}

/* @ 0x4d77b0  the page: 0xe build (0x26f fades in, the dialog's address opaque), 0xf write and remove, 0x7c a
 * change, 0x265 the line in the dialog address's colour, 0x267 / 0x26f and 0x268 / 0x270 that colour faded */
int optSoundProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    float r[4];
    (void)param;
    switch (msg) {
    case GMP_INIT_DIALOG:
        if (!create(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        gmpSetColor(g->addr, 0xffffffffu);
        return 1;
    case GMP_TERM_DIALOG:
        writeSettings(g);
        destroy(g);
        return 1;
    case GMP_NOTIFY:
        if (!from)
            return 1;
        switch (from->nmb) {
        case 0x27d9:
            effectsRows(g);
            writeSettings(g);
            break;
        case 0x27da:
            sndPrimarySetVolume((float)(gmrSliderGet(from) - 100) * 0.2f);
            modernSaveMasterVolume(gmrSliderGet(from));     /* (modern: kept in RcCarsRe.ini MasterVolume) */
            break;
        case 0x27df:
            musicRows(g);
            writeSettings(g);
            break;
        case 0x27db:
            sndSetMaster(((float)gmrSliderGet(from) - 100.0f) * 0.2f);
            break;
        case 0x27e0:
            musicSetVolume((float)gmrSliderGet(from) - 100.0f);
            break;
        case 0x27e1:
            musicPlay(2, 1, gmrEnumGetValue(from, gmrEnumGetIndex(from)));
            break;
        }
        return 1;
    case 0x265:
        r[0] = s_line[0];
        r[1] = s_line[1];
        r[2] = s_line[2];
        r[3] = s_line[3];
        gmrRule(r, gmpGetColor(g->addr), 2, 0x400000);
        return 1;
    case 0x267:
    case 0x26f:
        gmpAnimColor(g->addr, 3, 0, 0xff, 0.5f, 0, 1);
        return 1;
    case 0x268:
    case 0x270:
        gmpAnimColor(g->addr, 3, 0xff, 0, 0.5f, 0, 1);
        return 1;
    }
    return 1;
}
