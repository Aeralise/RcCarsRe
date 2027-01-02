/* The Options screen's "Video options" page (handler 0x4c6280) and "Advanced video" page (handler 0x4c6300), with
 * the gamma setter 0x4ace80 and the quality switches 0x4acec0.
 *
 * Video options (table 0x56ee68: {key, id, 0}): the resolution (`&ENM` 0x2760: "%ix%i" of every driver mode of 16 /
 * 32 bits from 640 x 480 on, VideoRace/XResolution / YResolution), the colour depth (0x2761: 16 bit 0x2769 / 32 bit
 * 0x2768 as the modes have them, VideoRace/BPP), Run in window (0x2762 Off / On, Video/VIDEO_RunInWindow), Texture
 * quality (0x2763 Low / Medium / High = VIDEO_TexQual 2 / 1 / 0), Render quality (0x2764 Low / Medium / High =
 * RenderQual 0 / 1 / 2), Effects quality (0x2765, SFXQual 0 / 1 / 2) and Gamma (`&SLD` 0x2766 1 .. 200 step 20,
 * VIDEO_Gamma; only with the global Gamma_Changes, live through 0x4ace80). Two statics at the bottom: 0xd48 "Video
 * driver" (0x2773, underlined) and 0xd49 the driver's name. Run in window is selectable only when the driver can
 * render in a window and the chosen resolution exists in the chosen depth in the desktop's format (0x4c6dd0).
 *
 * Advanced video (table 0x56eec8: {key, id, help}): Triple buffer (0x276d Off / On, VIDEO_TripleBuf), Light map
 * brightness (`&SLD` 0x2772 0 .. 100 step 10, VIDEO_LMBrightness), FPS limit (0x276f: No limit 0x2770 = 0, then
 * 35 .. 70 step 5 through the format 0x2771, FPS_Limit); every frame the focused row's title and help text go into
 * the statics 0x277e / 0x277f (0x4c6390), hidden while no row has the focus.
 *
 * Both pages write the settings when they go and then derive the quality switches (0x4acec0); the configuration
 * reaches Saves\RCCars.crs at the exit (cfg.c). Rebuild: the resolution, the colour depth, Run in window and Triple
 * buffer are stored only - the rebuilt renderer keeps the game resolution of RcCarsRe.ini [Display] in its own window
 * (rhw.c lists the display's modes after it for this page). */
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "gamefont.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "modern.h"

#define K016 0x3c888889u                /* 0x55475c 1/60 */
#define K041 0x3d2aaaabu                /* 0x554758 1/24 */

static float kf(unsigned u)
{
    union {
        unsigned u;
        float f;
    } v;
    v.u = u;
    return v.f;
}

/* the next row: y0 = y1 + 1/60 (fst), y1 = that unrounded sum + 1/24 (fstp) */
static void nextRow(float *r)
{
    double t = (double)r[3] + (double)kf(K016);
    r[1] = (float)t;
    r[3] = (float)(t + (double)kf(K041));
}

static int cfgIntOr(const char *section, const char *key, int def)
{
    int v;
    return cfgGetInt(section, key, &v) ? v : def;
}

/* @ 0x4ace80  the gamma v / 100, only with the global Gamma_Changes */
void gmrVideoGamma(int v)
{
    int on;
    if (cfgGetInt(NULL, "Gamma_Changes", &on) && on)
        rhwSetGamma((float)((double)v * (double)0.01f));
}

/* @ 0x4acec0  the detail switches from Video/RenderQual (0: off, 1: the lights on, 2: all) and Video/SFXQual
 * (0: off, 1: the cheap effects, 2: all); a quality outside 0 .. 2 is used as the switch value itself. (The
 * original's variables are always registered; the rebuild's store has no registered defaults, so a missing one
 * reads as 2, the default the other interim readers (lmtint.c, carshadow.c) assume.) */
/* (restored Visual options, menuoptvis.c; rebuild only) a switch of that page keeps its own value while the
 * configuration's Video/VIDEO_CustomFx is 1 */
static void qualitySet(const char *key, int v)
{
    if (g_modern.visualOptions && cfgIntOr("Video", "VIDEO_CustomFx", 0) && optVisualOwns(key))
        return;
    cfgSetInt("Video", key, v);
}
#define cfgSetInt(sec, key, v) qualitySet(key, v)

void gmrVideoQuality(void)
{
    int rq = 2, sq = 2, rLo, rHi, sLo, sHi;
    cfgGetInt("Video", "RenderQual", &rq);
    switch (rq) {
    case 0:
        rLo = rHi = 0;
        break;
    case 1:
        rLo = 1;
        rHi = 0;
        break;
    case 2:
        rLo = rHi = 1;
        break;
    default:
        rLo = rHi = rq;
        break;
    }
    cfgGetInt("Video", "SFXQual", &sq);
    switch (sq) {
    case 0:
        sLo = sHi = 0;
        break;
    case 1:
        sLo = 1;
        sHi = 0;
        break;
    case 2:
        sLo = sHi = 1;
        break;
    default:
        sLo = sHi = sq;
        break;
    }
    cfgSetInt("Video", "VIDEO_LightMaps", rLo);
    cfgSetInt("Video", "VIDEO_Light", rLo);
    cfgSetInt("Video", "VIDEO_CharLight", rHi);
    cfgSetInt("Video", "VIDEO_EnvMap", rLo);
    cfgSetInt("Video", "VIDEO_WaterCoast", rLo);
    cfgSetInt("Video", "VIDEO_AnimObj", 1);
    cfgSetInt("Video", "VIDEO_Detailer", rHi);
    cfgSetInt("Video", "VIDEO_Fog", 1);
    cfgSetInt("Video", "VIDEO_CarShadow", sLo);
    cfgSetInt("Video", "VIDEO_DirtCarEff", sHi);
    cfgSetInt("Video", "VIDEO_DustEff", sLo);
    cfgSetInt("Video", "VIDEO_HatchSmokeEff", sHi);
    cfgSetInt("Video", "VIDEO_PeopSole", sHi);
    cfgSetInt("Video", "VIDEO_WheelTrace", sHi);
    cfgSetInt("Video", "VIDEO_Sun", 1);
    cfgSetInt("Video", "VIDEO_ExhaustGas", sLo);
    cfgSetInt("Video", "VIDEO_WaterTrace", sLo);
    cfgSetInt("Video", "VIDEO_Burst", sLo);
    cfgSetInt("Video", "VIDEO_RoadCarShadow", sLo);
    cfgSetInt("Video", "VIDEO_Stream", sLo);
}
#undef cfgSetInt

/* ======== Video options ======== */

static const struct {
    const char *key;
    int id;
} s_video[] = {                                         /* 0x56ee68 */
    {"", 0x2760}, {"", 0x2761}, {"VIDEO_RunInWindow", 0x2762}, {"VIDEO_TexQual", 0x2763},
    {"RenderQual", 0x2764}, {"SFXQual", 0x2765}, {"VIDEO_Gamma", 0x2766}};
#define NVIDEO ((int)(sizeof(s_video) / sizeof(s_video[0])))

/* the resolution enum's item value: the driver mode's number (the original keeps the mode's pointer) */
static RHWMODE *modeOf(GMPADDR *a)
{
    RHWDRIVER *d = rhwGetDriver();
    int i = gmrEnumGetIndex(a), v;
    if (!d || i < 0 || i >= gmrEnumCount(a))
        return NULL;
    v = gmrEnumGetValue(a, i);
    return v >= 0 && v < d->nModes ? d->modes[v] : NULL;
}

/* @ 0x4c6dd0  Run in window: only when the driver renders in a window (caps 4) and the chosen resolution exists in
 * the chosen depth with flag 1 (the desktop's format); else Off and not selectable */
static void windowRow(GMPGROUP *g)
{
    GMPADDR *depth = gmpGroupFind(g, 0, 0x2761), *win;
    RHWDRIVER *d;
    RHWMODE *m;
    int bpp, i, ok = 0;
    bpp = gmrEnumGetValue(depth, gmrEnumGetIndex(depth));
    m = modeOf(gmpGroupFind(g, 0, 0x2760));
    win = gmpGroupFind(g, 0, 0x2762);
    d = rhwGetDriver();
    if (!m || !d) {
        gmpGroupSetSelectable(g, win, 0);
        return;
    }
    if (d->caps & RHWC_WINDOWED)
        for (i = 0; i < d->nModes; i++) {
            RHWMODE *x = d->modes[i];
            if (x->width == m->width && x->height == m->height && x->bpp == bpp && (x->flags & 1))
                ok = 1;
        }
    if (ok) {
        gmpGroupSetSelectable(g, win, 1);
        return;
    }
    gmrEnumSelect(win, 0, 0);
    gmpGroupSetSelectable(g, win, 0);
}

/* @ 0x4c6910  the modes and the settings into the widgets, the driver's name */
static int videoRead(GMPGROUP *g)
{
    RHWDRIVER *d = rhwGetDriver();
    GMPADDR *a, *s;
    char text[0x40];
    int w = 0, h = 0, has16 = 0, has32 = 0, bpp = 0, i, v, k;
    cfgGetInt("VideoRace", "XResolution", &w);
    cfgGetInt("VideoRace", "YResolution", &h);
    a = gmpGroupFind(g, GMR_ENM, 0x2760);
    for (i = 0; d && i < d->nModes; i++) {
        RHWMODE *m = d->modes[i];
        if (m->bpp == 16)
            has16 = 1;
        else if (m->bpp == 32)
            has32 = 1;
        else
            continue;
        if (m->width < 0x280 || m->height < 0x1e0)
            continue;
        _snprintf(text, sizeof(text), "%ix%i", m->width, m->height);
        text[sizeof(text) - 1] = 0;
        if (gmrEnumFind(a, text) == -1 && (k = gmrEnumAdd(a, (UINT_PTR)text, i)) >= 0 && m->width == w &&
            m->height == h)
            gmrEnumSelect(a, k, 0);
    }
    a = gmpGroupFind(g, GMR_ENM, 0x2761);
    if (has16)
        gmrEnumAdd(a, 0x2769, 0x10);
    if (has32)
        gmrEnumAdd(a, 0x2768, 0x20);
    cfgGetInt("VideoRace", "BPP", &bpp);
    gmrEnumSelect(a, (bpp == 0x10 || bpp != 0x20 || !has32) ? 0 : has16 != 0, 0);
    for (i = 0; i < NVIDEO; i++) {
        if (!s_video[i].key[0])
            continue;
        a = gmpGroupFind(g, 0, s_video[i].id);
        v = 0;
        cfgGetInt("Video", s_video[i].key, &v);
        switch (s_video[i].id) {
        case 0x2762:
        case 0x2764:
        case 0x2765:
            gmrEnumSelect(a, v, 0);
            break;
        case 0x2763:
            gmrEnumSelect(a, v == 0 ? 2 : v == 1 ? 1 : 0, 0);
            break;
        case 0x2766:
            if (cfgIntOr(NULL, "Gamma_Changes", 0))
                gmrSliderSet(a, v);
            else
                gmpGroupSetSelectable(g, a, 0);
            break;
        }
    }
    if (!(s = gmpGroupFind(g, GMR_STT, 0xd48)))
        return 0;
    gmrStaticSetText(s, 0x2773);
    if (!(s = gmpGroupFind(g, GMR_STT, 0xd49)) || !d)
        return 0;
    gmrStaticSetText(s, (UINT_PTR)"%s", d->name);
    windowRow(g);
    return 1;
}

/* @ 0x4c6c10  the widgets into the settings, then the quality switches (0x4acec0) */
static void videoWrite(GMPGROUP *g)
{
    GMPADDR *a = gmpGroupFind(g, 0, 0x2760);
    RHWMODE *m = modeOf(a);
    int i, v;
    if (m) {
        cfgSetInt("VideoRace", "XResolution", m->width);
        cfgSetInt("VideoRace", "YResolution", m->height);
    }
    a = gmpGroupFind(g, 0, 0x2761);
    v = gmrEnumGetValue(a, gmrEnumGetIndex(a));
    if (v == 0x20 || v == 0x10)
        cfgSetInt("VideoRace", "BPP", v);
    for (i = 0; i < NVIDEO; i++) {
        if (!s_video[i].key[0])
            continue;
        a = gmpGroupFind(g, 0, s_video[i].id);
        switch (s_video[i].id) {
        case 0x2764:
        case 0x2765:
            if (g_modern.visualOptions && cfgIntOr("Video", s_video[i].key, -1) != gmrEnumGetIndex(a) &&
                cfgIntOr("Video", "VIDEO_CustomFx", 0)) {
                /* (restored Visual options, menuoptvis.c: a new quality sets every switch again) */
                cfgSetInt("Video", "VIDEO_CustomFx", 0);
                logLevel(5, "Options: %s changed: the Visual options' own choice is replaced by the quality\n",
                         s_video[i].key);
            }
            cfgSetInt("Video", s_video[i].key, gmrEnumGetIndex(a));
            break;
        case 0x2762:
            cfgSetInt("Video", s_video[i].key, gmrEnumGetIndex(a));
            break;
        case 0x2763:
            cfgSetInt("Video", s_video[i].key, gmrEnumGetValue(a, gmrEnumGetIndex(a)));
            break;
        case 0x2766:
            if (cfgIntOr(NULL, "Gamma_Changes", 0))
                cfgSetInt("Video", s_video[i].key, gmrSliderGet(a));
            break;
        }
    }
    gmrVideoQuality();
    windowRow(g);
}

/* an enum row: the title at half the width, the value 0.4 .. (0.65 of the rest) */
static GMPADDR *enumRow(GMPGROUP *g, int id, const float *r)
{
    GMPADDR *e = gmpGroupCreateMember(g, GMR_ENM, id, 0x2006);
    if (!e)
        return NULL;
    gmpSetRect(e, r);
    gmrEnumSetup(e, (UINT_PTR)(unsigned short)id, NULL, 0.5f, 1);
    gmrEnumSetup(e, 0, NULL, 0.4f, 1);
    gmrEnumSetValueWidth(e, 0.65f);
    return e;
}

/* @ 0x4c64f0 */
static int videoCreate(GMPGROUP *g)
{
    float r[4];
    GMPADDR *a;
    int i;
    r[0] = kf(0x3e133333);                      /* 0.14375 */
    r[1] = 0.75f;
    r[2] = kf(0x3f2428f6);                      /* 0.6412 */
    r[3] = kf(0x3f4aaaab);                      /* 0.7916667 */
    a = gmpGroupCreateMember(g, GMR_STT, 0xd48, 6);
    gmpSetRect(a, r);
    gmrStaticSetLine(a, 0x400000, -1);
    gmrStaticSetStyle(a, g_fontSmash26, 0x100001, 0xffffff, 0);
    r[1] = kf(0x3f4ccccd);                      /* 0.8 */
    r[3] = kf(0x3f555555);                      /* 0.8333333 */
    a = gmpGroupCreateMember(g, GMR_STT, 0xd49, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash20, 0x120001, 0xffffff, 0);
    r[0] = kf(0x3e15c28f);                      /* 0.14625 */
    r[2] = kf(0x3f2b851f);                      /* 0.67 */
    r[1] = kf(0x3e666666);                      /* 0.225 */
    r[3] = kf(0x3e888888);                      /* 0.26666665 */
    for (i = 0; i < NVIDEO; i++) {
        int id = s_video[i].id;
        switch (id) {
        case 0x2760:
        case 0x2761:
            if (!enumRow(g, id, r))
                return 0;
            break;
        case 0x2762:
            if (!(a = enumRow(g, id, r)))
                return 0;
            gmrEnumOffOn(a);
            break;
        case 0x2763:                            /* Low, Medium, High = 2, 1, 0 */
            if (!(a = enumRow(g, id, r)))
                return 0;
            gmrEnumAdd(a, 0x19, 2);
            gmrEnumAdd(a, 0x1a, 1);
            gmrEnumAdd(a, 0x1b, 0);
            break;
        case 0x2764:
        case 0x2765:                            /* Low, Medium, High = 0, 1, 2 */
            if (!(a = enumRow(g, id, r)))
                return 0;
            gmrEnumAdd(a, 0x19, 0);
            gmrEnumAdd(a, 0x1a, 1);
            gmrEnumAdd(a, 0x1b, 2);
            break;
        case 0x2766:
            if (!(a = gmpGroupCreateMember(g, GMR_SLD, id, 0x2006)))
                return 0;
            gmpSetRect(a, r);
            gmrSliderSetup(a, (UINT_PTR)(unsigned short)id, NULL, 0.5f);
            gmrSliderSetup(a, 0, NULL, 0.4f);
            gmrSliderSetRange(a, 1, 200, 20);
            break;
        default:
            continue;
        }
        nextRow(r);
    }
    return videoRead(g);
}

/* @ 0x4c6890 */
static void videoDestroy(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NVIDEO; i++)
        gmpDestroyAddressPtr(gmpGroupFind(g, s_video[i].id == 0x2766 ? GMR_SLD : GMR_ENM, s_video[i].id));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, 0xd48));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, 0xd49));
}

/* @ 0x4c6280  the page: 0xe build (then 0x26f fades the widgets in), 0xf write back and remove, 0x7c a change
 * (0x4c6d90: the colour depth -> Run in window, the gamma live) */
int optVideoProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    (void)param;
    switch (msg) {
    case GMP_INIT_DIALOG:
        if (!videoCreate(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        videoWrite(g);
        videoDestroy(g);
        return 1;
    case GMP_NOTIFY:
        if (!from)
            return 1;
        if (from->nmb == 0x2761)
            windowRow(g);
        else if (from->nmb == 0x2766)
            gmrVideoGamma(gmrSliderGet(from));
        return 1;
    }
    return 1;
}

/* ======== Advanced video ======== */

static const struct {
    const char *key;
    int id;
    unsigned help;
} s_adv[] = {                                           /* 0x56eec8 */
    {"VIDEO_TripleBuf", 0x276d, 0x2780}, {"VIDEO_LMBrightness", 0x2772, 0x2781}, {"FPS_Limit", 0x276f, 0x2782}};
#define NADV ((int)(sizeof(s_adv) / sizeof(s_adv[0])))

/* @ 0x4c6390  GMP_TIMER: the focused row's title and help text into the statics, hidden without one. (The original
 * keeps comparing with the title static's id after the first hit; no row has that id.) */
static void advHelp(GMPGROUP *g)
{
    GMPADDR *f = gmpGroupGetFocus(g, NULL, NULL);
    unsigned color = 0;
    int i;
    if (f)
        for (i = 0; i < NADV; i++)
            if (f->nmb == s_adv[i].id) {
                gmrStaticSetText(gmpGroupFind(g, GMR_STT, 0x277e), (UINT_PTR)(unsigned short)s_adv[i].id);
                gmrStaticSetText(gmpGroupFind(g, GMR_STT, 0x277f), (UINT_PTR)(unsigned short)s_adv[i].help);
                color = 0xffffffffu;
                break;
            }
    gmpSetColor(gmpGroupFind(g, GMR_STT, 0x277e), color);
    gmpSetColor(gmpGroupFind(g, GMR_STT, 0x277f), color);
}

/* @ 0x4c7230  the settings into the widgets (FPS_Limit: the item with that value, else the first) */
static int advRead(GMPGROUP *g)
{
    int i, k, v;
    for (i = 0; i < NADV; i++) {
        GMPADDR *a;
        v = 0;
        cfgGetInt("Video", s_adv[i].key, &v);
        a = gmpGroupFind(g, 0, s_adv[i].id);
        if (s_adv[i].id == 0x2772)
            gmrSliderSet(a, v);
        else if (s_adv[i].id == 0x276f) {
            gmrEnumSelect(a, 0, 0);
            for (k = 0; k < gmrEnumCount(a); k++)
                if (gmrEnumGetValue(a, k) == v)
                    gmrEnumSelect(a, k, 0);
        } else
            gmrEnumSelect(a, v, 0);
    }
    return 1;
}

/* @ 0x4c7320  the widgets into the settings, then the quality switches (0x4acec0) */
static void advWrite(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NADV; i++) {
        GMPADDR *a = gmpGroupFind(g, 0, s_adv[i].id);
        if (s_adv[i].id == 0x2772)
            cfgSetInt("Video", s_adv[i].key, gmrSliderGet(a));
        else if (s_adv[i].id == 0x276f)
            cfgSetInt("Video", s_adv[i].key, gmrEnumGetValue(a, gmrEnumGetIndex(a)));
        else
            cfgSetInt("Video", s_adv[i].key, gmrEnumGetIndex(a));
    }
    gmrVideoQuality();
}

/* @ 0x4c6ee0 */
static int advCreate(GMPGROUP *g)
{
    float r[4];
    char text[0x40];
    GMPADDR *a;
    int i, v;
    r[0] = kf(0x3e15c28f);                      /* 0.14625 */
    r[2] = kf(0x3f2b851f);                      /* 0.67 */
    r[1] = kf(0x3e666666);                      /* 0.225 */
    r[3] = kf(0x3e888888);                      /* 0.26666665 */
    for (i = 0; i < NADV; i++) {
        int id = s_adv[i].id;
        if (id == 0x276d || id == 0x276f) {
            if (!(a = enumRow(g, id, r)))
                return 0;
            if (id == 0x276d)
                gmrEnumOffOn(a);
        } else if (id == 0x2772) {
            if (!(a = gmpGroupCreateMember(g, GMR_SLD, id, 0x2006)))
                return 0;
            gmpSetRect(a, r);
            gmrSliderSetup(a, (UINT_PTR)(unsigned short)id, NULL, 0.5f);
            gmrSliderSetRange(a, 0, 100, 10);
            gmrSliderSetup(a, 0, NULL, 0.4f);
        } else
            continue;
        nextRow(r);
    }
    r[0] = kf(0x3e133333);                      /* 0.14375 */
    r[1] = kf(0x3f266666);                      /* 0.65 */
    r[2] = kf(0x3f2428f6);                      /* 0.6412 */
    r[3] = kf(0x3f311111);                      /* 0.69166666 */
    a = gmpGroupCreateMember(g, GMR_STT, 0x277e, 6);
    gmpSetRect(a, r);
    gmrStaticSetLine(a, 0x400000, 0xffffff);
    gmrStaticSetStyle(a, g_fontSmash26, 1, 0, 0);
    r[1] = kf(0x3f333333);                      /* 0.7 */
    r[3] = 1.0f;
    a = gmpGroupCreateMember(g, GMR_STT, 0x277f, 6);
    gmpSetRect(a, r);
    gmrStaticSetStyle(a, g_fontSmash20, 0x20001, 0, 0);
    a = gmpGroupFind(g, GMR_ENM, 0x276f);
    gmrEnumAdd(a, 0x2770, 0);                   /* No limit, then 35 .. 70 fps */
    for (v = 0x23; v <= 0x46; v += 5) {
        _snprintf(text, sizeof(text), crsConvertPtr(0x2771), v);
        text[sizeof(text) - 1] = 0;
        gmrEnumAdd(a, (UINT_PTR)text, v);
    }
    return advRead(g);
}

/* @ 0x4c71b0 */
static void advDestroy(GMPGROUP *g)
{
    int i;
    for (i = 0; i < NADV; i++)
        gmpDestroyAddressPtr(gmpGroupFind(g, s_adv[i].id == 0x2772 ? GMR_SLD : GMR_ENM, s_adv[i].id));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, 0x277e));
    gmpDestroyAddressPtr(gmpGroupFind(g, GMR_STT, 0x277f));
}

/* @ 0x4c6300  the page: 3 the help texts, 0xe build (then 0x26f), 0xf write back and remove; 0x7c goes to the empty
 * 0x4fce40 */
int optAdvVideoProc(int msg, GMPADDR *from, void *param, GMPGROUP *g, GMPADDR *self)
{
    (void)from;
    (void)param;
    switch (msg) {
    case GMP_TIMER:
        advHelp(g);
        return 1;
    case GMP_INIT_DIALOG:
        if (!advCreate(g))
            return 0;
        gmpGroupBroadcast(g, 0x26f, NULL, 0, self);
        return 1;
    case GMP_TERM_DIALOG:
        advWrite(g);
        advDestroy(g);
        return 1;
    }
    return 1;
}
