/* GMR_HotKey (`&HKY`, 0x4b6900 - 0x4b77e0): a row of the Options page "Customize controls" - a title and two
 * bindings (two columns) of an action. Left / Right choose the column (one column for all the hot key widgets,
 * 0x149eb88), Enter or a left click on a column asks the group (message 0x280, the page lets only the player's
 * devices on) and captures the next key (0x49b410 .. 0x49b440 in src\core\gminput.c; Esc alone cancels) into that
 * column, Backspace / Delete / a right click clear it; each change notifies the group (GMP_NOTIFY with the column).
 * While the widget has the focus it takes Esc too (the original's 0x8c). The capturing column is red, the chosen
 * one white while the widget is active, else grey; a binding wider than its column scrolls (0x4b74f0). The widget
 * fades and slides in / out with the dialogs' 0x267 / 0x26f and 0x268 / 0x270 like `&ENM`.
 * Modern: the pixel sizes (insets, the arrow mark's offset) times UiScale (1 = the original), as in gmrenum.c. */
#include <math.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rhw.h"
#include "font.h"
#include "gamefont.h"
#include "gminput.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "modern.h"
#include "gamepad.h"

#define FTOL(x) ((int)(x))
#define PX(v) ((v) * g_modern.uiScale)

typedef struct GMRHOTKEY {          /* 0xf4 bytes in the original */
    FONT *font;                     /* +0x00 */
    char title[0x80];               /* +0x04 */
    float split1;                   /* +0x84 the title's share of the width */
    float split2;                   /* +0x88 where the second column starts */
    int mark;                       /* +0x8c the title's arrow mark */
    INPBIND bind[2];                /* +0x90, +0xa8 the two columns */
    int capture;                    /* +0xc0 the column being captured, -1 none */
    float mouse[2];                 /* +0xc4 */
    int active;                     /* +0xcc the columns lit (group focus, or the mouse over a column) */
    float slideDir[2];              /* +0xd0 */
    float slideAngle;               /* +0xd8 */
    float slideStart;               /* +0xdc */
    float scroll;                   /* +0xe0 a long binding's shift, screen widths */
    float delay;                    /* +0xe4 the pause before it scrolls (2 s) */
    int scrolled;                   /* +0xe8 it scrolled out once */
    int fade;                       /* +0xec 1 out, 2 in */
    float alpha;                    /* +0xf0 0 .. 0.5 */
} GMRHOTKEY;

static int s_column;                /* 0x149eb88 the chosen column of every hot key widget */

static GMRHOTKEY *hky(GMPADDR *a)
{
    return a && a->id == GMR_HKY ? (GMRHOTKEY *)a->user : NULL;
}

static int isAddr(const GMPADDR *a)
{
    return a && a->magic == GMP_MAGIC;
}

/* @ 0x4b76d0  the parts: the whole (slid), the title (to split1, 40 pixels short), the columns (split1 .. split2,
 * split2 .. the end) */
static void hkyRects(const GMRHOTKEY *e, GMPADDR *self, float *whole, float *title, float *col0, float *col1)
{
    float r[4], w;
    gmpGetRect(self, r);
    gmrSlideOffset(r, e->alpha, e->slideDir, e->slideAngle, e->slideStart);
    w = r[2] - r[0];
    if (whole)
        memcpy(whole, r, sizeof(r));
    if (title) {
        memcpy(title, r, sizeof(r));
        title[2] = (w * e->split1 + r[0]) - PX(40.0f) / (float)g_screenW;
    }
    if (col0) {
        memcpy(col0, r, sizeof(r));
        col0[0] = w * e->split1 + r[0];
        col0[2] = w * e->split2 + r[0];
    }
    if (col1) {
        memcpy(col1, r, sizeof(r));
        col1[0] = w * e->split2 + r[0];
    }
}

/* @ 0x4b75d0  the mouse: over a column of the focused widget, that column and the widget lit; a right click (0x76)
 * clears the chosen column */
static void hkyMouse(GMRHOTKEY *e, GMPADDR *self, int rightUp)
{
    float c0[4], c1[4];
    if (!isAddr(self) || !(self->flags & GMPA_SELECTABLE) || !(self->flags & GMPA_FOCUSED)) {
        e->active = 0;
        return;
    }
    hkyRects(e, self, NULL, NULL, c0, c1);
    if (r2dPointInRect(c0, e->mouse)) {
        e->active = 1;
        s_column = 0;
    } else if (r2dPointInRect(c1, e->mouse)) {
        e->active = 1;
        s_column = 1;
    }
    if (rightUp) {
        e->bind[s_column].count = 0;
        gmpGroupSendMsg(gmpGetGroup(self), GMP_NOTIFY, &s_column, self);
    }
}

/* the capture of the chosen column, when the group allows it (0x280) */
static void hkyStartCapture(GMRHOTKEY *e, GMPADDR *self)
{
    if (!gmpGroupSendMsg(gmpGetGroup(self), 0x280, &s_column, self))
        return;
    e->capture = s_column;
    padMenuAct(1);                                  /* (modern HapticsMenu) */
    inpRestCapture();                               /* 0x49b3e0 */
    inpCaptureStart(1);                             /* 0x49b410(the keyboard 0x49b3d0, Esc) */
}

static void hkyEndCapture(GMRHOTKEY *e)
{
    e->capture = -1;
    e->delay = 2.0f;
    e->scroll = 0.0f;
    e->scrolled = 0;
}

/* GMP_TIMER: the fade, the scroll's clock, the capture; a widget that lost the focus stops capturing */
static void hkyTimer(GMRHOTKEY *e, GMPADDR *self)
{
    if (e->fade == 1) {
        e->active = 0;
        if ((e->alpha -= g_gmp.dt) < 0.0f) {
            e->alpha = 0.0f;
            e->fade = 0;
        }
        return;
    }
    if (e->fade == 2) {
        e->active = 0;
        if ((e->alpha += g_gmp.dt) > 0.5f) {
            e->alpha = 0.5f;
            e->fade = 0;
        }
        return;
    }
    if (e->delay > 0.0f)
        e->delay -= g_gmp.dt;
    else
        e->scroll -= g_gmp.dt * 0.1f;
    if (e->capture != -1) {
        INPDEV *dev = NULL;
        int count = 3, keys[3];
        e->scroll = 0.0f;
        if (inpCapture(&dev, &count, keys)) {
            if (count > 0) {
                INPBIND b;
                int k;
                memset(&b, 0, sizeof(b));
                inpBindSetDev(&b, dev);
                b.count = count;
                for (k = 0; k < count && k < 3; k++)
                    b.key[k] = keys[k];
                gmrHotKeySet(self, e->capture, &b);
                gmpGroupSendMsg(gmpGetGroup(self), GMP_NOTIFY, &e->capture, self);
            }
            hkyEndCapture(e);
        }
    }
    if (isAddr(self) && (self->flags & GMPA_FOCUSED))
        return;
    if (e->capture != -1) {
        inpCaptureStop();
        hkyEndCapture(e);
    }
    e->active = 0;
}

/* @ 0x4b74f0  a binding's text in its column; wider than the column it waits 2 s, scrolls out to the left and comes
 * in from the right */
static void hkyText(const char *text, GMRHOTKEY *e, const float *px, unsigned color)
{
    float shift, w = px[2] - px[0];
    int tw = fontTextWidth(e->font, text, 1);
    if ((float)tw <= w)
        shift = 0.0f;
    else {
        shift = e->scroll * (float)g_screenW;
        if (fabsf(shift) <= (float)tw) {
            if (e->scrolled && shift < 1.0f) {
                e->delay = 2.0f;
                e->scrolled = 0;
            }
        } else {
            e->scroll = w / (float)g_screenW;
            shift = w;
            e->scrolled = 1;
        }
    }
    fontDrawTextShiftF(e->font, text, px, 0x100001, color, shift, 0.0f);
}

/* a column: its binding, or "none" (game string 0x13) */
static void hkyColumn(GMRHOTKEY *e, int col, const float *rect, unsigned color)
{
    float r[4], px[4];
    memcpy(r, rect, sizeof(r));
    r[0] = PX(16.0f) / (float)g_screenW + rect[0];
    r2dToScreen(r, px);
    if (e->bind[col].count > 0)
        hkyText(inpBindName(&e->bind[col]), e, px, color);
    else
        fontDrawTextF(e->font, crsConvertPtr(0x13), px, 0x100001, color);
}

/* 0x265: drawn with the dialog */
static void hkyDraw(GMRHOTKEY *e, GMPADDR *self)
{
    float whole[4], title[4], c0[4], c1[4], px[4];
    unsigned base, a, white, c;
    int sel = isAddr(self) && (self->flags & GMPA_SELECTABLE);
    hkyRects(e, self, whole, title, c0, c1);
    base = sel ? ((self->flags & GMPA_FOCUSED) ? 0xffffff : 0xd0d0d0) : 0xd0d0d0;
    if (e->alpha < 0.0f)
        a = 0;
    else if (e->alpha > 0.5f)
        a = 255;
    else
        a = (unsigned)FTOL(e->alpha * 510.0f) & 0xff;
    a <<= 24;
    white = a | 0xffffff;
    if (e->title[0]) {
        r2dToScreen(title, px);
        fontDrawTextF(e->font, e->title, px, 0x200001, base | a);
        gmrRule(title, base | a, 2, 0x400000);
        if (e->mark)
            gmrArrowMark(white, PX(16.0f) / (float)g_screenW + title[2], (title[3] + title[1]) * 0.5f, sel, 1, 0);
    }
    if (e->capture == 0)
        c = a | 0xff0000;
    else if (e->active == 1 && s_column == 0)
        c = white;
    else
        c = a | 0xd0d0d0;
    hkyColumn(e, 0, c0, c);
    if (e->capture == 1)
        c = a | 0xff0000;
    else if (e->active == 1 && s_column == 1)
        c = white;
    else
        c = a | 0xd0d0d0;
    hkyColumn(e, 1, c1, c);
}

/* 0x8c: the frame's actions (all of them while capturing) */
static int hkyKeys(GMRHOTKEY *e, GMPADDR *self, const INPUTMAP *m)
{
    if (e->capture != -1)
        return 1;
    if (inpFired(m, INP_ESC))
        return 1;
    if (inpFired(m, INP_LEFT)) {
        if (s_column == 1)
            s_column = 0;
        return 1;
    }
    if (inpFired(m, INP_RIGHT)) {
        if (s_column == 0)
            s_column = 1;
        return 1;
    }
    if (inpFired(m, INP_ENTER) && s_column != -1) {
        hkyStartCapture(e, self);
        return 1;
    }
    if (inpFired(m, INP_BACKSPACE) || inpFired(m, INP_DELETE)) {
        e->bind[s_column].count = 0;
        gmpGroupSendMsg(gmpGetGroup(self), GMP_NOTIFY, &s_column, self);
        return 1;
    }
    return 0;
}

/* @ 0x4b6900  GMR_HotKey */
int gmrHotKeyProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static const float full[4] = {0.0f, 0.0f, 1.0f, 1.0f};     /* 0x564830 */
    GMRHOTKEY *e = (GMRHOTKEY *)user;
    int res = 0;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    if (msg > 0x70 && msg < 0x78 && e) {            /* mouse messages: the position */
        e->mouse[0] = ((const float *)param)[0];
        e->mouse[1] = ((const float *)param)[1];
        hkyMouse(e, self, msg == 0x76);
    }
    switch (msg) {
    case GMP_CREATE:
        if (!(e = (GMRHOTKEY *)memCalloc(1, sizeof(GMRHOTKEY))))
            return 0;
        gmpSetUserData(self, e);
        e->font = g_fontSmash26;
        e->capture = -1;
        e->scroll = 0.0f;
        e->delay = 2.0f;
        e->scrolled = 0;
        e->fade = 0;
        e->alpha = 0.5f;
        e->active = 0;
        e->mark = 1;
        gmpSetRect(self, full);
        gmpSetColor(self, 0xffffffffu);
        gmrSlideInit(&e->slideAngle, e->slideDir, &e->slideStart);
        return 1;
    case GMP_DESTROY:
        memFree(e);
        gmpSetUserData(self, NULL);
        return 1;
    case GMP_TIMER:
        hkyTimer(e, self);
        return 1;
    case GMP_SET_USERDATA:
    case GMP_SET_COLOR:
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    case GMP_GOT_GROUP_FOCUS:
        e->active = 1;
        return 1;
    case GMP_LOST_GROUP_FOCUS:
        if (e->capture != -1) {
            e->capture = -1;
            inpCaptureStop();
        }
        return 1;
    case 0x71:                                      /* the mouse came: the focus */
        if (isAddr(self) && (self->flags & GMPA_SELECTABLE))
            gmpGroupSetFocus(gmpGetGroup(self), self);
        return 1;
    case 0x72:                                      /* it left */
        e->active = 0;
        return 1;
    case 0x75:                                      /* the left button up over a column: capture */
        if (e->active == 1)
            hkyStartCapture(e, self);
        return 1;
    case 0x8c:
        return hkyKeys(e, self, (const INPUTMAP *)param);
    case 0x265:
        hkyDraw(e, self);
        return 1;
    case 0x267:                                     /* fade and slide in */
    case 0x26f:
        e->active = 0;
        e->fade = 2;
        e->alpha = 0.0f;
        return 1;
    case 0x268:                                     /* out */
    case 0x270:
        e->active = 0;
        e->fade = 1;
        e->alpha = 0.5f;
        return 1;
    }
    return 0;
}

/* @ 0x4b73d0  the title (a game string or text), the font (NULL: Smash26), the columns' places */
int gmrHotKeySetup(GMPADDR *a, UINT_PTR title, FONT *font, float split1, float split2)
{
    GMRHOTKEY *e = hky(a);
    if (!e)
        return 0;
    strncpy(e->title, crsConvertPtr(title), 0x80);
    e->font = font ? font : g_fontSmash26;
    e->split1 = split1;
    e->split2 = split2;
    return 1;
}

/* @ 0x4b7430  a column's binding (NULL: cleared) */
int gmrHotKeySet(GMPADDR *a, int col, const INPBIND *b)
{
    GMRHOTKEY *e = hky(a);
    if (!e || col < 0 || col >= 2)
        return 0;
    if (b)
        e->bind[col] = *b;
    else
        e->bind[col].count = 0;
    return 1;
}

/* @ 0x4b7480 */
int gmrHotKeyGet(GMPADDR *a, int col, INPBIND *out)
{
    GMRHOTKEY *e = hky(a);
    if (!e || col < 0 || col >= 2)
        return 0;
    *out = e->bind[col];
    return 1;
}

/* @ 0x4b74c0  the chosen column (of every hot key widget): 0 / 1 */
int gmrHotKeyColumn(GMPADDR *a)
{
    return hky(a) ? s_column != 0 : 0;
}
