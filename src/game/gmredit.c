/* GMR_Edit (`&EDT`, class proc 0x4b3650) and its setters 0x4b41e0 .. 0x4b4640: a one-line text entry with a
 * title on its left, a rule under the title, the row mark, a caret and horizontal scrolling. Its 0x1ac-byte record
 * (the widget's user data):
 *   +0x000 font (Smash26 by default), +0x004 title[0x40], +0x044 the title's share of the width, +0x048 the gap
 *   after it, +0x04c the most characters (0x3f), +0x050 read only, +0x054 the characters that are refused[0x80],
 *   +0x0d4 the text shown while empty and not focused[0x40], +0x114 the prefix (" ", 0x55ed4c), +0x134 the
 *   text[0x40], +0x174 the alignment (0, 0x10000 centred, 0x20000 right), +0x178 the caret, +0x17c the first
 *   character shown, +0x180 the row mark on, +0x184 the title's lift (0.0066666), +0x188 the mouse, +0x190 the
 *   slide-in direction, +0x198 its angle, +0x19c its start, +0x1a0 the caret's blink time, +0x1a4 the fade
 *   (1 out, 2 in), +0x1a8 its time.
 * Characters come as GMP_KEY_PRESSED (0x70) from the window's WM_CHAR (0x48c25c, gmwin.c) to the focus owner. */
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "font.h"
#include "mem.h"
#include "gminput.h"
#include "gamefont.h"
#include "gmr.h"
#include "gmrdlg.h"
#include "gmrwidget.h"

typedef struct GMREDIT {
    FONT *font;                     /* +0x000 */
    char title[0x40];               /* +0x004 */
    float split;                    /* +0x044 */
    float gap;                      /* +0x048 */
    int max;                        /* +0x04c */
    int readOnly;                   /* +0x050 */
    char refused[0x80];             /* +0x054 */
    char empty[0x40];               /* +0x0d4 */
    char prefix[0x20];              /* +0x114 */
    char text[0x40];                /* +0x134 */
    unsigned align;                 /* +0x174 */
    int caret;                      /* +0x178 */
    int scroll;                     /* +0x17c */
    int mark;                       /* +0x180 */
    float lift;                     /* +0x184 */
    float mouse[2];                 /* +0x188 */
    float slideDir[2];              /* +0x190 */
    float slideAngle;               /* +0x198 */
    float slideStart;               /* +0x19c */
    float blink;                    /* +0x1a0 */
    int fade;                       /* +0x1a4 */
    float fadeTime;                 /* +0x1a8 */
} GMREDIT;

static const float s_full[4] = {0.0f, 0.0f, 1.0f, 1.0f};               /* 0x564830 */
static char s_buf[0x400];                                               /* 0x57d8c0 */

static GMREDIT *rec(GMPADDR *a)
{
    return a && a->id == GMR_EDT ? (GMREDIT *)a->user : NULL;
}

/* @ 0x4b41e0  title (a game string or text), font (NULL: Smash26), the title's share, read only (p5 unused) */
int gmrEditSetup(GMPADDR *a, const char *title, FONT *font, float split, int mark, unsigned readOnly)
{
    GMREDIT *e = rec(a);
    (void)mark;
    if (!e)
        return 0;
    strncpy(e->title, crsConvertPtr((UINT_PTR)title), 0x40);
    e->font = font ? font : g_fontSmash26;
    e->split = split;
    e->readOnly = (int)readOnly;
    return 1;
}

/* @ 0x4b4240  the title's share (0 .. 1, else refused) */
int gmrEditSetSplit(GMPADDR *a, float split)
{
    GMREDIT *e = rec(a);
    if (!e || !(split >= 0.0f && split <= 1.0f))
        return 0;
    e->split = split;
    return 1;
}

/* @ 0x4b4430  the gap after the title (above 1e-6, else refused) */
int gmrEditSetGap(GMPADDR *a, float gap)
{
    GMREDIT *e;
    if (!a || a->id != GMR_EDT || !(gap > 1e-6f) || !(e = rec(a)))
        return 0;
    e->gap = gap;
    return 1;
}

/* @ 0x4b43f0  the most characters (at most 0x3f) */
int gmrEditSetMax(GMPADDR *a, int n)
{
    GMREDIT *e = rec(a);
    if (!e)
        return 0;
    if (n > 0x3e)
        n = 0x3f;
    e->max = n;
    e->text[n] = 0;
    return 1;
}

/* @ 0x4b4380  the characters the entry refuses (fewer than 0x80) */
int gmrEditSetForbidden(GMPADDR *a, const char *chars)
{
    GMREDIT *e = rec(a);
    if (!e || !chars || strlen(chars) >= 0x80)
        return 0;
    strcpy(e->refused, chars);
    return 1;
}

/* @ 0x4b4290  the text's alignment: 0, 0x10000 centred, 0x20000 right (else refused) */
int gmrEditSetAlign(GMPADDR *a, unsigned align)
{
    GMREDIT *e = rec(a);
    if (!e || (align != 0 && align != 0x20000 && align != 0x10000))
        return 0;
    e->align = align;
    return 1;
}

/* @ 0x4b4330  the text shown while the entry is empty and not focused (a game string or text, 0x3f characters) */
UINT_PTR gmrEditSetEmpty(GMPADDR *a, UINT_PTR text)
{
    GMREDIT *e = rec(a);
    const char *s;
    if (!e)
        return 0;
    s = (const char *)crsConvertPtr(text);
    strncpy(e->empty, s ? s : "", 0x3f);
    e->empty[0x3f] = 0;
    return text;
}

/* @ 0x4b44c0  the slide-in: 0 none, 0x10000 from the right (angle 180), else from the left */
int gmrEditSetSlide(GMPADDR *a, unsigned flags)
{
    GMREDIT *e = rec(a);
    if (!e)
        return 0;
    if (!flags) {
        e->slideDir[0] = e->slideDir[1] = 0.0f;         /* 0x70c9a8 */
        e->slideAngle = 0.0f;
    } else if (flags & 0x10000) {
        e->slideDir[0] = 0.0f, e->slideDir[1] = 1.0f;   /* 0x55ea30 */
        e->slideAngle = 180.0f;
    } else {
        e->slideDir[0] = 0.0f, e->slideDir[1] = 1.0f;   /* 0x55ea20 */
        e->slideAngle = 0.0f;
    }
    return 1;
}

/* @ 0x4b42d0  the text (at most the most characters), the caret at its end */
int gmrEditSetText(GMPADDR *a, const char *text)
{
    GMREDIT *e = rec(a);
    if (!e)
        return 0;
    strncpy(e->text, text, (size_t)e->max);
    e->text[e->max] = 0;
    e->scroll = 0;
    e->caret = (int)strlen(e->text);
    return 1;
}

/* @ 0x4b4470 */
char *gmrEditGetText(GMPADDR *a, char *out, unsigned size)
{
    GMREDIT *e = rec(a);
    unsigned n;
    if (!e || size < 2)
        return NULL;
    n = (unsigned)e->max + 1;
    if (size - 1 < n)
        n = size - 1;
    strncpy(out, e->text, n);
    return out;
}

/* @ 0x4b4560  the widget's rectangle (slid in), the title's part and the text's part */
static void rects(GMREDIT *e, GMPADDR *self, float *all, float *title, float *text)
{
    float r[4];
    gmpGetRect(self, r);
    gmrSlideOffset(r, e->fadeTime, e->slideDir, e->slideAngle, e->slideStart);
    if (all)
        memcpy(all, r, sizeof(r));
    if (title) {
        memcpy(title, r, sizeof(r));
        title[2] = (r[2] - r[0]) * e->split + r[0];
    }
    r[0] = (r[2] - r[0]) * e->split + r[0] + e->gap;
    if (r[2] <= r[0])
        r[0] = r[2];
    if (text)
        memcpy(text, r, sizeof(r));
}

/* the prefix and the text from its first shown character */
static void shown(GMREDIT *e, const char *text)
{
    size_t n = strlen(e->prefix);
    strcpy(s_buf, e->prefix);
    lstrcpynA(s_buf + n, text + e->scroll, (int)(sizeof(s_buf) - n));
}

/* @ 0x4b4640  the first shown character moved until the caret fits */
static void scrollToCaret(GMREDIT *e, const float *r)
{
    if (e->caret < e->scroll) {
        e->scroll = e->caret;
        return;
    }
    for (;;) {
        int w, cw;
        shown(e, e->text);
        s_buf[strlen(e->prefix) + (size_t)(e->caret - e->scroll)] = 0;
        w = fontTextWidth(e->font, s_buf, e->align | 1);
        cw = fontCellWidth(e->font);
        if ((float)(w + cw) / (float)g_screenW < r[2] - r[0])
            return;
        e->scroll++;
    }
}

static void notifyText(GMPADDR *self, GMREDIT *e, int msg)
{
    gmpGroupSendMsg(gmpGetGroup(self), msg, e->text, self);
}

/* @ 0x4b3d43 ..  the draw (0x265) */
static void draw(GMPADDR *self, GMREDIT *e)
{
    float title[4], text[4], r[4], t = e->fadeTime;
    unsigned mask, a, col;
    const char *s;
    int alpha;
    rects(e, self, NULL, title, text);
    if (!(self->flags & GMPA_SELECTABLE))
        mask = 0xd0d0d0u;
    else
        mask = (self->flags & GMPA_FOCUSED) ? 0xffffffu : 0xd0d0d0u;
    if (t < 0.0f)
        alpha = 0;
    else if (!(t <= 0.5f))
        alpha = 255;
    else
        alpha = (int)(t * 510.0f);
    a = (unsigned)(alpha & 0xff) << 24;
    col = mask | a;
    if (e->title[0]) {
        float px[4];
        r[0] = title[0], r[1] = title[1] - e->lift, r[2] = title[2], r[3] = title[3] - e->lift;
        r2dToScreen(r, px);
        fontDrawTextF(e->font, e->title, px, 0x200001, col);
        gmrRule(r, col, 2, 0x400000);
        if (e->mark)
            gmrArrowMark(a | 0xffffffu, title[0] - 16.0f / (float)g_screenW, (title[3] + title[1]) * 0.5f,
                         (self->flags & GMPA_SELECTABLE) != 0, 0, 0);
    }
    s = e->text;
    if (!e->text[0] && (self->flags & GMPA_SELECTABLE) && !(self->flags & GMPA_FOCUSED))
        s = e->empty;
    shown(e, s);
    {
        float px[4];
        r2dToScreen(text, px);
        fontDrawTextF(e->font, s_buf, px, e->align | 0x200001, col);
    }
    if ((self->flags & GMPA_FOCUSED) && !e->readOnly && 0.0f < e->blink) {     /* the caret */
        float x = text[0], w, sw = (float)g_screenW, full;
        int lineH;
        full = (float)fontTextWidth(e->font, s_buf, 1) / sw;
        s_buf[strlen(e->prefix) + (size_t)(e->caret - e->scroll)] = 0;
        if ((e->align & 0x30000) == 0x10000)
            x = (((text[0] + text[2]) - full) - 1.0f / sw) * 0.5f;
        else if ((e->align & 0x30000) == 0x20000)
            x = text[2] - full;
        x = x + (float)fontTextWidth(e->font, s_buf, 1) / sw;
        if (e->caret < (int)strlen(e->text))
            w = (float)(fontCharWidth(e->font, (unsigned char)e->text[e->caret], 1) + 1 +
                        fontSpacing(e->font, 1) * 2);
        else
            w = (float)fontCellWidth(e->font) * 0.5f;
        w = ((w / sw - (float)fontSpacing(e->font, 1) / sw) - 2.0f / sw);
        lineH = fontLineHeight(e->font);
        {
            float d = ((text[3] - text[1]) - (float)lineH / (float)g_screenH) * 0.5f;
            r[0] = x, r[1] = text[1] + d, r[2] = x + w, r[3] = text[3] - d;
        }
        r2dRect(r, 0xafafafafu, 4);
    }
}

/* @ 0x4b3650  GMR_Edit */
int gmrEditProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMREDIT *e = (GMREDIT *)user;
    float r[4];
    int res = 0, n;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    if (msg > 0x70 && msg < 0x78 && e && param) {       /* the mouse's place */
        e->mouse[0] = ((const float *)param)[0];
        e->mouse[1] = ((const float *)param)[1];
    }
    switch (msg) {
    case GMP_CREATE:
        if (!(e = (GMREDIT *)memCalloc(1, sizeof(GMREDIT)))) {
            logLevel(0, "EDIT: No memory\n");
            return 0;
        }
        gmpSetUserData(self, e);
        gmpSetRect(self, s_full);
        e->font = g_fontSmash26;
        e->gap = 0.0f;
        e->max = 0x3f;
        strncpy(e->prefix, " ", strlen(" "));
        e->caret = 0;
        e->fadeTime = 0.5f;
        e->blink = 0.5f;
        e->scroll = 0;
        e->mark = 1;
        e->align = 0;
        e->empty[0] = 0;
        e->fade = 0;
        e->lift = 0.0066666668f;
        gmrSlideInit(&e->slideAngle, e->slideDir, &e->slideStart);
        return 1;
    case GMP_DESTROY:
        memFree(e);
        gmpSetUserData(self, NULL);
        return 1;
    case GMP_TIMER:
        if (!e)
            return 1;
        if (e->fade == 1) {
            e->fadeTime = e->fadeTime - g_gmp.dt;
            if (e->fadeTime < 0.0f) {
                e->fadeTime = 0.0f;
                e->fade = 0;
            }
        } else if (e->fade == 2) {
            e->fadeTime = g_gmp.dt + e->fadeTime;
            if (0.5f < e->fadeTime) {
                e->fadeTime = 0.5f;
                e->fade = 0;
            }
        } else {
            e->blink = e->blink - g_gmp.dt;
            if (e->blink < -0.4f)
                e->blink = 0.5f;
        }
        return 1;
    case GMP_SET_USERDATA:
    case GMP_TIMER_CLASS:
        return 1;
    case GMP_SET_FOCUS:
        if (self->flags & GMPA_SELECTABLE)
            gmrPlaySound(1, self->nmb);
        return 1;
    case GMP_KILL_FOCUS:                /* the text to the screen (0x27f) */
        if (gmpGetGroup(self) && e)
            notifyText(self, e, 0x27f);
        return 1;
    case GMP_INIT_APP:
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
    case 0x72:
    case 0x73:
        return 1;
    case 0x71:                          /* the mouse over it: the focus, when selectable */
        if (self->flags & GMPA_SELECTABLE)
            gmpGroupSetFocus(gmpGetGroup(self), self);
        return 1;
    case GMP_KEY_PRESSED:               /* a character: inserted at the caret unless refused */
        if ((self->flags & GMPA_FOCUSED) && e && !e->readOnly && param) {
            char c = (char)*(const int *)param;
            const char *f = e->refused;
            while (*f && *f != c)
                f++;
            if ((c > 0x1f || c < 0) && !*f && (int)strlen(e->text) < e->max) {
                strcpy(s_buf, e->text + e->caret);
                strcpy(e->text + e->caret + 1, s_buf);
                e->text[e->caret] = c;
                e->caret++;
                rects(e, self, NULL, NULL, r);
                scrollToCaret(e, r);
            }
        }
        return 1;
    case 0x8c: {                        /* the keys while focused */
        const INPUTMAP *m = (const INPUTMAP *)param;
        if (!(self->flags & GMPA_FOCUSED) || !e || e->readOnly || !m)
            return 0;
        rects(e, self, NULL, NULL, r);
        if (inpFired(m, INP_ENTER)) {
            notifyText(self, e, GMP_NOTIFY);
            return 1;
        }
        if (inpFired(m, INP_BACKSPACE)) {
            if (e->caret > 0) {
                n = e->caret--;
                memmove(e->text + n - 1, e->text + n, strlen(e->text + n) + 1);
                if (e->caret < e->scroll)
                    e->scroll = e->caret - 5 < 0 ? 0 : e->caret - 5;
            }
            return 1;
        }
        if (inpFired(m, INP_LEFT)) {
            if (e->caret < 1)
                return 1;
            e->caret--;
        } else if (inpFired(m, INP_RIGHT)) {
            if ((int)strlen(e->text) <= e->caret)
                return 1;
            e->caret++;
        } else if (inpFired(m, INP_HOME)) {
            e->caret = 0;
        } else if (inpFired(m, INP_END)) {
            e->caret = (int)strlen(e->text);
        } else {
            return 0;
        }
        scrollToCaret(e, r);
        return 1;
    }
    case 0x265:
        if (e)
            draw(self, e);
        return 1;
    case 0x267:
    case 0x26f:
        if (e) {
            e->fade = 2;
            e->fadeTime = 0.0f;
        }
        return 1;
    case 0x268:
    case 0x270:
        if (e) {
            e->fade = 1;
            e->fadeTime = 0.5f;
        }
        return 1;
    }
    return 0;
}
