/* GMR_Slider (`&SLD`, 0x4ba0c0 - 0x4bb420): an integer value between a minimum and a maximum in steps, with a
 * title on the left (its share of the width, a rule under it, an arrow mark before it) and on the right a bar of
 * the texture `sliderbar` between two arrows, its tick marks (one per step) and a knob at the value. The arrows
 * (mouse or the Left / Right actions) step the value, Home / End take it to the minimum / maximum, a click on the
 * bar takes the step nearest to the click; every change notifies the group (GMP_NOTIFY with the value). The
 * focused widget's title is white, else grey; the arrow under the mouse or just pressed lights up. On the dialogs'
 * 0x267 / 0x26f the widget fades and slides in, on 0x268 / 0x270 out (the slide of 0x4ac530 as the enums').
 * The value steps are leaves in src\game\gmrsldmath.c (compared in the harness). Read from the disassembly of
 * 0x4ba0c0, 0x4bad10 .. 0x4bb420.
 * Modern: the pixel sizes (arrows, insets, ticks, knob, the title's mark) times UiScale, as the enums' (1 = the
 * original). */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "tex.h"
#include "rhw.h"
#include "font.h"
#include "gamefont.h"
#include "gminput.h"
#include "gmr.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "gmrslider.h"
#include "modern.h"

#define PX(v) ((v) * g_modern.uiScale)   /* modern: the pixel sizes times UiScale (1 = the original) */
#define FTOL(x) ((int)(x))

static TEXTURE *s_bar;              /* 0x149ebd4 sliderbar */

static const float s_uvLeftOff[4] = {0.0f, 0.0f, 1.0f, 0.125f};        /* 0x56e060 */
static const float s_uvLeft[4] = {0.0f, 0.125f, 1.0f, 0.25f};          /* 0x56e070 */
static const float s_uvLeftLit[4] = {0.0f, 0.25f, 1.0f, 0.375f};       /* 0x56e080 */
static const float s_uvRightOff[4] = {1.0f, 0.0f, 0.0f, 0.125f};       /* 0x56e090 */
static const float s_uvRight[4] = {1.0f, 0.125f, 0.0f, 0.25f};         /* 0x56e0a0 */
static const float s_uvRightLit[4] = {1.0f, 0.25f, 0.0f, 0.375f};      /* 0x56e0b0 */
static const float s_uvLeftCap[4] = {0.0f, 0.375f, 1.0f, 0.5f};        /* 0x56e0c0 */
static const float s_uvBarOff[4] = {0.75f, 0.0f, 1.0f, 0.125f};        /* 0x56e0d0 */
static const float s_uvBar[4] = {0.75f, 0.125f, 1.0f, 0.25f};          /* 0x56e0e0 */
static const float s_uvBarFill[4] = {0.75f, 0.375f, 1.0f, 0.5f};       /* 0x56e0f0 */
static const float s_uvTick[4] = {0.465f, 0.5f, 0.545f, 0.625f};       /* 0x56e100 */
static const float s_uvTickLit[4] = {0.465f, 0.625f, 0.545f, 0.75f};   /* 0x56e110 */
static const float s_uvKnob[4] = {0.435f, 0.75f, 0.575f, 0.875f};      /* 0x56e120 */

static GMRSLIDER *sld(GMPADDR *a)
{
    return a && a->id == GMR_SLD ? (GMRSLIDER *)a->user : NULL;
}

static int isAddr(const GMPADDR *a)
{
    return a && a->magic == GMP_MAGIC;
}

static int selectable(const GMPADDR *a)
{
    return isAddr(a) && (a->flags & GMPA_SELECTABLE);
}

/* @ 0x4bb140  the parts: the whole (slid), the title, the arrows and the bar between them (full: the whole height
 * and the mouse areas - 32 pixels wide arrows, else the drawn ones: 64 pixels, the bar 38 pixels in) */
static void sldRects(const GMRSLIDER *s, GMPADDR *self, float *whole, float *title, float *left, float *right,
                     float *bar, int full)
{
    float r[4], m, y0, y1, w = (float)g_screenW;
    gmpGetRect(self, r);
    gmrSlideOffset(r, s->alpha, s->slideDir, s->slideAngle, s->slideStart);
    if (whole)
        memcpy(whole, r, sizeof(r));
    if (title) {
        memcpy(title, r, sizeof(r));
        title[2] = (r[2] - r[0]) * s->split + r[0];
    }
    r[0] = (r[2] - r[0]) * s->split + r[0];
    m = ((r[3] - r[1]) - PX(32.0f) / (float)g_screenH) * 0.5f;
    y0 = r[1] + m;
    y1 = r[3] - m;
    if (left) {
        left[0] = r[0];
        left[1] = full ? r[1] : y0;
        left[2] = (full ? PX(32.0f) : PX(64.0f)) / w + r[0];
        left[3] = full ? r[3] : y1;
    }
    if (right) {
        right[0] = r[2] - (full ? PX(32.0f) : PX(64.0f)) / w;
        right[1] = full ? r[1] : y0;
        right[2] = r[2];
        right[3] = full ? r[3] : y1;
    }
    if (bar) {
        bar[0] = (full ? PX(32.0f) : PX(38.0f)) / w + r[0];
        bar[1] = full ? r[1] : y0;
        bar[2] = r[2] - (full ? PX(32.0f) : PX(38.0f)) / w;
        bar[3] = full ? r[3] : y1;
    }
}

/* @ 0x4bb350  what the mouse is over (only while the widget has the focus) */
static void sldHover(GMRSLIDER *s, GMPADDR *self)
{
    float l[4], r[4], b[4];
    if (!selectable(self) || !(self->flags & GMPA_FOCUSED)) {
        s->hover = 0;
        return;
    }
    sldRects(s, self, NULL, NULL, l, r, b, 1);
    if (r2dPointInRect(l, s->mouse))
        s->hover = 1;
    else if (r2dPointInRect(r, s->mouse))
        s->hover = 2;
    else
        s->hover = 3;
}

/* the group hears of a change (0x43f530 / 0x43f4f0 with 0x7c and the value) */
static void notify(GMRSLIDER *s, GMPADDR *self)
{
    gmpGroupSendMsg(gmpGetGroup(self), GMP_NOTIFY, &s->value, self);
}

/* @ 0x4bae60 / 0x4baef0  an arrow's step, with the arrow sound */
static void sldArrow(GMRSLIDER *s, GMPADDR *self, int up)
{
    if (up ? sldInc(s) : sldDec(s))
        notify(s, self);
    if (selectable(self))
        gmrPlaySound(2, self->nmb);
}

/* the click on the bar (0x4bab27): the nearest step, the ends beyond the bar's drawn ends */
static void sldClickBar(GMRSLIDER *s, GMPADDR *self)
{
    float b[4];
    sldRects(s, self, NULL, NULL, NULL, NULL, b, 1);
    if (!r2dPointInRect(b, s->mouse))
        return;
    sldRects(s, self, NULL, NULL, NULL, NULL, b, 0);
    if (s->mouse[0] <= b[0]) {
        if (sldToMin(s))
            notify(s, self);
    } else if (b[2] <= s->mouse[0]) {
        if (sldToMax(s))
            notify(s, self);
    } else {
        double per = ((double)b[2] - b[0]) / (double)(s->max - s->min);
        if (sldSetStepped(s, FTOL(((double)s->mouse[0] - b[0]) / per + 0.5)))
            notify(s, self);
    }
}

/* 0x265: drawn with the dialog */
static void sldDraw(GMRSLIDER *s, GMPADDR *self)
{
    float whole[4], title[4], l[4], r[4], b[4], t[4], px[4], w = (float)g_screenW, per, knob, x;
    unsigned base, a, color, white;
    int on = selectable(self), v;
    sldRects(s, self, whole, title, l, r, b, 0);
    base = on ? ((self->flags & GMPA_FOCUSED) ? 0xffffffu : 0xd0d0d0u) : 0xd0d0d0u;
    if (s->alpha < 0.0f)
        a = 0;
    else if (s->alpha > 0.5f)
        a = 255;
    else
        a = (unsigned)FTOL(s->alpha * 510.0f) & 0xff;
    color = base | a << 24;
    white = a << 24 | 0xffffff;
    if (s->title[0]) {
        t[0] = title[0];
        t[1] = title[1] - s->titleRaise;
        t[2] = title[2];
        t[3] = title[3] - s->titleRaise;
        r2dToScreen(t, px);
        fontDrawTextF(s->font, s->title, px, 0x200001, color);
        gmrRule(t, color, 2, 0x400000);
        if (s->mark)
            gmrArrowMark(white, title[0] - PX(16.0f) / w, (title[3] + title[1]) * 0.5f, on, 0, 0);
    }
    per = (b[2] - b[0]) / (float)(s->max - s->min);
    knob = (float)(s->value - s->min) * per + b[0];
    if (!on) {
        r2dSprite(l, s_bar, white, 4, s_uvLeftOff);
        r2dSprite(r, s_bar, white, 4, s_uvRightOff);
        r2dSprite(b, s_bar, white, 4, s_uvBarOff);
    } else {
        r2dSprite(l, s_bar, white, 4,
                  s->hover == 1 || (s->press > 0.0f && s->pressDown) ? s_uvLeftLit : s_uvLeft);
        r2dSprite(r, s_bar, white, 4,
                  s->hover == 2 || (s->press > 0.0f && !s->pressDown) ? s_uvRightLit : s_uvRight);
        t[0] = PX(8.0f) / w + b[0];             /* the groove between the arrows */
        t[1] = b[1];
        t[2] = b[2] - PX(8.0f) / w;
        t[3] = b[3];
        r2dSprite(t, s_bar, white, 4, s_uvBar);
        r2dSprite(l, s_bar, white, 4, s_uvLeftCap);
        if (PX(8.0f) / w < knob - b[0]) {       /* the filled part up to the knob */
            t[0] = PX(8.0f) / w + b[0];
            t[2] = knob;
            r2dSprite(t, s_bar, white, 4, s_uvBarFill);
        }
        if (knob - b[0] < PX(64.0f) / w) {      /* (near the left end the groove again right of the knob) */
            t[0] = knob;
            t[2] = b[2] - PX(8.0f) / w;
            r2dSprite(t, s_bar, white, 4, s_uvBar);
        }
    }
    t[1] = b[1];                                /* the ticks, one per step */
    t[3] = b[3];
    for (v = s->min; (double)v <= (double)s->step * 0.5 + (double)s->max; v += s->step) {
        x = (float)(v - s->min) * per + b[0];
        t[0] = x - PX(2.0f) / w;
        t[2] = PX(3.0f) / w + x;
        r2dSprite(t, s_bar, white, 4, s->hover >= 1 && s->hover <= 3 ? s_uvTickLit : s_uvTick);
    }
    t[0] = knob - PX(4.0f) / w;                 /* the knob */
    t[2] = PX(5.0f) / w + knob;
    r2dSprite(t, s_bar, white, 4, s_uvKnob);
}

/* @ 0x4ba0c0  GMR_Slider */
int gmrSliderProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMRSLIDER *s = (GMRSLIDER *)user;
    const INPUTMAP *m = (const INPUTMAP *)param;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    if (msg > 0x70 && msg < 0x78 && s) {            /* mouse messages: the position */
        s->mouse[0] = ((const float *)param)[0];
        s->mouse[1] = ((const float *)param)[1];
        sldHover(s, self);
    }
    switch (msg) {
    case GMP_CREATE:
        if (!(s = (GMRSLIDER *)memCalloc(1, sizeof(GMRSLIDER)))) {
            logLevel(0, "SLIDER: No memory\n");
            return 0;
        }
        gmpSetUserData(self, s);
        gmpSetRect(self, (const float[4]){0.0f, 0.0f, 1.0f, 1.0f});
        s->font = g_fontSmash26;
        s->split = 0.0f;
        s->value = 0;
        s->min = 0;
        s->max = 10;
        s->step = 1;
        s->mark = 1;
        s->titleRaise = 0.0066666668f;
        gmrSlideInit(&s->slideAngle, s->slideDir, &s->slideStart);
        if (!s_bar && !(s_bar = texFind("sliderbar")))
            logLevel(0, "SLIDER: can't find texture: sliderbar\n");
        return 1;
    case GMP_DESTROY:
        memFree(s);
        gmpSetUserData(self, NULL);
        return 1;
    case GMP_TIMER:
        if (s->fade == 1) {
            if ((s->alpha -= g_gmp.dt) < 0.0f) {
                s->alpha = 0.0f;
                s->fade = 0;
            }
            return 1;
        }
        if (s->fade == 2) {
            if ((s->alpha += g_gmp.dt) > 0.5f) {
                s->alpha = 0.5f;
                s->fade = 0;
            }
            return 1;
        }
        if (s->press > 0.0f)
            s->press -= g_gmp.dt;
        sldHover(s, self);
        return 1;
    case GMP_SET_USERDATA:
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    case GMP_SET_FOCUS:
        if (selectable(self))
            gmrPlaySound(1, self->nmb);
        return 1;
    case 0x71:                                      /* the mouse came: the focus */
        if (selectable(self))
            gmpGroupSetFocus(gmpGetGroup(self), self);
        return 1;
    case 0x72:
        s->hover = 0;
        return 1;
    case 0x73:                                      /* a click: an arrow or the bar */
        if (s->hover == 1)
            sldArrow(s, self, 0);
        else if (s->hover == 2)
            sldArrow(s, self, 1);
        else if (s->hover == 3)
            sldClickBar(s, self);
        return 1;
    case 0x8c:                                      /* the frame's actions: Left, Right, Home, End */
        if (inpFired(m, INP_LEFT)) {
            sldArrow(s, self, 0);
            return 1;
        }
        if (inpFired(m, INP_RIGHT)) {
            sldArrow(s, self, 1);
            return 1;
        }
        if (inpFired(m, INP_HOME)) {
            if (sldToMin(s))
                notify(s, self);
            return 1;
        }
        if (inpFired(m, INP_END)) {
            if (sldToMax(s))
                notify(s, self);
            return 1;
        }
        return 0;
    case 0x265:
        sldDraw(s, self);
        return 1;
    case 0x267:                                     /* fade and slide in */
    case 0x26f:
        s->hover = 0;
        s->fade = 2;
        s->alpha = 0.0f;
        return 1;
    case 0x268:                                     /* out */
    case 0x270:
        s->hover = 0;
        s->fade = 1;
        s->alpha = 0.5f;
        return 1;
    }
    return 0;
}

/* @ 0x4bad10  the title (a game string or text, 0: none), the font (NULL: Smash26) and the title's share of the
 * width (the original takes a fifth argument and ignores it) */
int gmrSliderSetup(GMPADDR *a, UINT_PTR title, FONT *font, float split)
{
    GMRSLIDER *s = sld(a);
    if (!s)
        return 0;
    if (title)
        strncpy(s->title, crsConvertPtr(title), 0x80);
    s->font = font ? font : g_fontSmash26;
    s->split = split;
    return 1;
}

/* @ 0x4bad70 */
int gmrSliderSetRange(GMPADDR *a, int min, int max, int step)
{
    GMRSLIDER *s = sld(a);
    if (!s)
        return 0;
    sldSetRange(s, min, max, step);
    return 1;
}

/* @ 0x4bae00 */
int gmrSliderSet(GMPADDR *a, int value)
{
    GMRSLIDER *s = sld(a);
    if (!s)
        return 0;
    sldSetValue(s, value);
    return 1;
}

/* @ 0x4bae40 */
int gmrSliderGet(GMPADDR *a)
{
    GMRSLIDER *s = sld(a);
    return s ? s->value : 0;
}
