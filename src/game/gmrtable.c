/* GMR_Table (`&TBL`, class proc 0x4bbd80) with its setters 0x4bc200 .. 0x4bccf0, the draw 0x4bcd70, the mouse hit
 * 0x4bd350 / 0x4bd2e0 and the frees 0x4bd4f0 / 0x4bd570. Every table widget has a 0x30-byte record (its user data):
 *   +0x00 the scroll bar (`&VSB`), +0x04 the column count, +0x08 the columns' widths (fractions of the inner
 *   rectangle), +0x0c the row count, +0x10 the rows (0xc bytes: + 0 the cells, + 4 the height, + 8 the row's data),
 *   +0x14 the header's cells, +0x18 the header's height, +0x1c (0x4bc670's third argument), +0x20 the selected row,
 *   +0x24 the first row shown, +0x28 flags (0x100000 a rule under the header, 0x400000 one under the table),
 *   +0x2c flags 2 (bit 0: an arrow mark at every row).
 * A cell (0x18 bytes) is {font, font flags, colour, flags (0x400000 a rule under the text, 0x100000 over it), its
 * text (a copy), + 0x14 bit 0: the text runs to the table's right edge}; a cell without text asks the table's
 * screen to draw it (message 0x275).
 *
 * The results page (raceresults.c) keeps its one table's rows itself (its interim, see there): the class procedure
 * hands that widget's messages to resultsTableProc.
 * The scroll bar `&VSB` (src\game\gmrvsb.c) is made by 0x4bc290 and follows the rows (0x4bc5a0, 0x4bcc10,
 * 0x4bccf0), the first row (0x4bca20) and the keys (0x4bbd80); its clicks come back as 0x274. */
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "rhw.h"
#include "font.h"
#include "mem.h"
#include "gminput.h"
#include "gmr.h"
#include "gmrdlg.h"
#include "gmrwidget.h"
#include "crtsort.h"
#include "gmrvsb.h"

typedef struct TCELL {              /* 0x18 bytes */
    FONT *font;                     /* +0x00 */
    unsigned fontFlags;             /* +0x04 */
    unsigned color;                 /* +0x08 */
    unsigned flags;                 /* +0x0c */
    char *text;                     /* +0x10 */
    int span;                       /* +0x14 */
} TCELL;

typedef struct TROW {               /* 0xc bytes */
    TCELL *cells;                   /* +0x00 */
    float height;                   /* +0x04 */
    void *data;                     /* +0x08 */
} TROW;

typedef struct GMRTABLE {           /* 0x30 bytes */
    GMPADDR *vsb;                   /* +0x00 */
    int cols;                       /* +0x04 */
    float *widths;                  /* +0x08 */
    int rows;                       /* +0x0c */
    TROW *row;                      /* +0x10 */
    TCELL *head;                    /* +0x14 */
    float headHeight;               /* +0x18 */
    int head1c;                     /* +0x1c */
    int selected;                   /* +0x20 */
    int first;                      /* +0x24 */
    unsigned flags;                 /* +0x28 */
    unsigned flags2;                /* +0x2c */
} GMRTABLE;

static const float s_full[4] = {0.0f, 0.0f, 1.0f, 1.0f};               /* 0x564830 */
static char s_fmt[0x400];                                               /* 0x57d8c0 */
static GMRTBLCMP s_sortCmp;                                             /* 0x149ebd8 */
static int s_sortParam;                                                 /* 0x149ebdc */

static GMRTABLE *rec(GMPADDR *a)
{
    return a && a->id == GMR_TBL ? (GMRTABLE *)a->user : NULL;
}

/* @ 0x4bd570  the cells of row i (-1: the header) freed */
static int freeRow(GMRTABLE *t, int i)
{
    TCELL **cells;
    TROW *r = NULL;
    int c;
    if (!t || i < -1 || i >= t->rows)
        return 0;
    if (i == -1)
        cells = &t->head;
    else
        cells = &(r = &t->row[i])->cells;
    if (*cells) {
        for (c = 0; c < t->cols; c++)
            memFree((*cells)[c].text);
        memFree(*cells);
        *cells = NULL;
    }
    if (r) {
        r->data = NULL;
        r->height = 0.0f;
    } else {
        t->head1c = 0;
        t->headHeight = 0.0f;
    }
    return 1;
}

/* @ 0x4bd4f0 */
static void freeTable(GMRTABLE *t)
{
    int i;
    if (!t)
        return;
    memFree(t->widths);
    freeRow(t, -1);
    if (t->row) {
        for (i = 0; i < t->rows; i++)
            freeRow(t, i);
        memFree(t->row);
    }
    memFree(t);
}

/* @ 0x4bc200  the columns (count, widths), the scroll bar (may be NULL), the flags; once per table */
int gmrTableSetup(GMPADDR *a, GMPADDR *vsb, int cols, const float *widths, unsigned flags, unsigned flags2)
{
    GMRTABLE *t = rec(a);
    if (!t || cols < 0 || !widths || t->cols > 0 || t->widths || t->vsb || t->row)
        return 0;
    if (vsb) {
        if (vsb->id != GMP_FOURCC('&', 'V', 'S', 'B'))
            return 0;
        t->vsb = vsb;
    }
    t->cols = cols;
    if (!(t->widths = (float *)memCalloc((size_t)cols, 4)))
        return 0;
    memcpy(t->widths, widths, (size_t)cols * 4);
    t->flags = flags;
    t->flags2 = flags2;
    return 1;
}

/* @ 0x4bc560  the table's scroll bar */
static int setScrollBar(GMPADDR *a, GMPADDR *vsb)
{
    GMRTABLE *t;
    if (!a || !vsb || a->id != GMR_TBL || vsb->id != GMP_FOURCC('&', 'V', 'S', 'B') || !(t = (GMRTABLE *)a->user))
        return 0;
    t->vsb = vsb;
    return 1;
}

/* @ 0x4bc360  the scroll bar right of the table below its header (its width kept), the arrows 38 px (of 600) of
 * its height, the rows, the first row 0, the rows shown */
static int updateScrollBar(GMPADDR *a)
{
    GMRTABLE *t = rec(a);
    float rv[4], r[4], w, f;
    if (!t || !t->vsb)
        return 0;
    gmpGetRect(t->vsb, rv);
    w = (float)((double)rv[2] - (double)rv[0]);
    gmpGetRect(a, r);
    /* (0x4bc3ad: fabs(1.0) < 1e-6 would give 0 - a constant test, never true) */
    r[1] = (float)(((double)r[3] - (double)r[1]) * (double)t->headHeight + (double)r[1]);
    r[0] = r[2];
    r[2] = (float)((double)r[2] + (double)w);
    gmpSetRect(t->vsb, r);
    f = (float)(38.0 / (((double)r[3] - (double)r[1]) * 600.0));     /* 0x5547b4 38, 0x5547b8 600 */
    gmrVsbSetOwner(t->vsb, a, f, (float)(1.0 - (double)f));
    gmrVsbSetCount(t->vsb, gmrTableRowCount(a));
    gmrVsbSetPos(t->vsb, 0);
    gmrVsbSetPage(t->vsb, gmrTableVisibleRows(a));
    return 1;
}

/* @ 0x4bc290  a scroll bar `&VSB` of that id and width right of the table (from below its header) */
int gmrTableAddScrollBar(GMPADDR *a, int id, float width)
{
    GMPGROUP *g;
    GMRTABLE *t;
    GMPADDR *vsb;
    float r[4];
    if (!a || !(g = gmpGetGroup(a)) || a->id != GMR_TBL || !(t = (GMRTABLE *)a->user) ||
        !(vsb = gmpGroupCreateMember(g, GMP_FOURCC('&', 'V', 'S', 'B'), id, 6)))
        return 0;
    gmpGetRect(a, r);
    r[1] = (float)(((double)r[3] - (double)r[1]) * (double)t->headHeight + (double)r[1]);
    r[0] = r[2];
    r[2] = (float)((double)r[2] + (double)width);
    gmpSetRect(vsb, r);
    setScrollBar(a, vsb);
    updateScrollBar(a);
    return 1;
}

/* @ 0x4bc470  the columns' widths (as many as the table has columns) */
int gmrTableSetWidths(GMPADDR *a, const float *widths)
{
    GMRTABLE *t = rec(a);
    int i;
    if (!t || !widths)
        return 0;
    for (i = 0; i < t->cols; i++)
        t->widths[i] = widths[i];
    return 1;
}

/* @ 0x4bc4c0  the header's height (not negative) */
int gmrTableSetHeadHeight(GMPADDR *a, float height)
{
    GMRTABLE *t;
    if (!a || height < 0.0f || !(t = rec(a)))
        return 0;
    t->headHeight = height;
    return 1;
}

/* @ 0x4bc500  every row's height (not negative) */
int gmrTableSetRowHeights(GMPADDR *a, float height)
{
    GMRTABLE *t;
    int i;
    if (!a || height < 0.0f || !(t = rec(a)))
        return 0;
    if (t->row)
        for (i = 0; i < t->rows; i++)
            t->row[i].height = height;
    return 1;
}

/* @ 0x4bc670  the header row's height and its cells */
int gmrTableSetHeader(GMPADDR *a, float height, int p3)
{
    GMRTABLE *t = rec(a);
    if (!t || t->cols <= 0 || !t->widths)
        return 0;
    t->headHeight = height;
    t->head1c = p3;
    t->head = (TCELL *)memCalloc((size_t)t->cols, sizeof(TCELL));
    return t->head != NULL;
}

/* @ 0x4bc5a0  a new row (height, data) at the end; its number + 1, -1 when it fails */
int gmrTableAddRow(GMPADDR *a, float height, void *data)
{
    GMRTABLE *t = rec(a);
    TROW *r;
    if (!t || t->cols <= 0 || !t->widths)
        return -1;
    if (!(r = (TROW *)memRealloc(t->row, (size_t)(t->rows + 1) * sizeof(TROW))))
        return -1;
    t->row = r;
    r[t->rows].height = height;
    r[t->rows].data = data;
    if (!(r[t->rows].cells = (TCELL *)memCalloc((size_t)t->cols, sizeof(TCELL))))
        return -1;
    t->rows++;
    if (t->vsb)
        gmrVsbSetCount(t->vsb, t->rows);
    return t->rows;
}

static int setCell(TCELL *c, FONT *font, unsigned fontFlags, unsigned color, unsigned flags, UINT_PTR fmt,
                   va_list ap)
{
    _vsnprintf(s_fmt, sizeof(s_fmt) - 1, crsConvertPtr(fmt), ap);     /* sprintf(0x57d8c0, 0x401800(fmt), ...) */
    s_fmt[sizeof(s_fmt) - 1] = 0;
    memFree(c->text);
    c->text = NULL;
    if (!(c->text = memStrdup(s_fmt)))
        return 0;
    c->font = font;
    c->color = color;
    c->fontFlags = fontFlags;
    c->flags = flags;
    return 1;
}

/* @ 0x4bc6d0  a cell's font, flags, colour, rule flags and text (a game string or a format with its arguments) */
int gmrTableSetCell(GMPADDR *a, int row, int col, FONT *font, unsigned fontFlags, unsigned color, unsigned flags,
                    UINT_PTR fmt, ...)
{
    GMRTABLE *t = rec(a);
    va_list ap;
    int r;
    if (!t || !font || !fmt || col < 0 || col >= t->cols || row < 0 || row >= t->rows || !t->row || !t->widths ||
        !t->row[row].cells)
        return 0;
    va_start(ap, fmt);
    r = setCell(&t->row[row].cells[col], font, fontFlags, color, flags, fmt, ap);
    va_end(ap);
    return r;
}

/* @ 0x4bc7d0  a header cell (its flags 0) */
int gmrTableSetHeadCell(GMPADDR *a, int col, FONT *font, unsigned fontFlags, unsigned color, int unused,
                        UINT_PTR fmt, ...)
{
    GMRTABLE *t = rec(a);
    va_list ap;
    int r;
    (void)unused;
    if (!t || !font || !fmt || col < 0 || col >= t->cols || !t->head || !t->widths)
        return 0;
    va_start(ap, fmt);
    r = setCell(&t->head[col], font, fontFlags, color, 0, fmt, ap);
    va_end(ap);
    return r;
}

/* @ 0x4bca80  how many rows from the first shown fit under the header (-1 for a negative height) */
int gmrTableVisibleRows(GMPADDR *a)
{
    GMRTABLE *t = rec(a);
    float acc;
    int i;
    if (!t)
        return -1;
    if (t->rows < 1)
        return 0;
    if (!t->row || t->first < 0 || t->first >= t->rows)
        return -1;
    acc = t->headHeight;
    for (i = t->first; i < t->rows; i++) {
        if (t->row[i].height < -1e-6f)
            return -1;
        acc = acc + t->row[i].height;
        if (1.0f < acc)
            break;
    }
    return i - t->first;
}

/* @ 0x4bc8b0  the row whose data is that (-1 none) */
int gmrTableFindData(GMPADDR *a, const void *data)
{
    GMRTABLE *t = rec(a);
    int i;
    if (!t)
        return -1;
    for (i = 0; i < t->rows; i++)
        if (t->row[i].data == data)
            return i;
    return -1;
}

/* @ 0x4bca20  the first row shown: not below 0, not past the last full page; the scroll bar follows */
int gmrTableSetFirst(GMPADDR *a, int first)
{
    GMRTABLE *t = rec(a);
    int last;
    if (!t)
        return 0;
    last = t->rows - gmrTableVisibleRows(a);
    if (first < 0)
        first = 0;
    if (last < first)
        first = last;
    t->first = first;
    if (t->vsb)
        gmrVsbSetPos(t->vsb, t->first);
    return 1;
}

/* @ 0x4bc8f0 */
int gmrTableGetSelected(GMPADDR *a)
{
    GMRTABLE *t = rec(a);
    if (!t || t->selected < 0 || t->selected >= t->rows)
        return -1;
    return t->selected;
}

/* @ 0x4bc920  the selected row's data */
void *gmrTableGetSelectedData(GMPADDR *a)
{
    GMRTABLE *t = rec(a);
    if (!t || t->selected < 0 || !t->row || t->selected >= t->rows)
        return NULL;
    return t->row[t->selected].data;
}

/* @ 0x4bc960 */
void *gmrTableGetData(GMPADDR *a, int row)
{
    GMRTABLE *t = rec(a);
    if (!t || !t->row || row < 0 || row >= t->rows)
        return NULL;
    return t->row[row].data;
}

/* @ 0x4bc9a0  (-1: none) */
int gmrTableSelect(GMPADDR *a, int row)
{
    GMRTABLE *t = rec(a);
    if (!t || !(row == -1 || (row >= 0 && row < t->rows)))
        return 0;
    t->selected = row;
    return 1;
}

/* @ 0x4bcb00 */
int gmrTableRowCount(GMPADDR *a)
{
    GMRTABLE *t = rec(a);
    return t ? t->rows : -1;
}

static int __cdecl sortThunk(const void *a, const void *b)     /* 0x4bcb20 */
{
    if (!s_sortCmp || !a || !b)
        return 0;
    return s_sortCmp(((const TROW *)a)->data, ((const TROW *)b)->data, s_sortParam);
}

/* @ 0x4bcb60  the rows sorted by cmp(data a, data b, param) (the C runtime's qsort, so equal rows end up as in the
 * original); the selection follows its row */
int gmrTableSort(GMPADDR *a, GMRTBLCMP cmp, int param)
{
    GMRTABLE *t = rec(a);
    void *sel = NULL;
    int i;
    if (!t)
        return 0;
    if (t->selected >= 0 && t->selected < t->rows)
        sel = t->row[t->selected].data;
    s_sortCmp = cmp;
    s_sortParam = param;
    crtQsort(t->row, (size_t)t->rows, sizeof(TROW), sortThunk);
    s_sortCmp = NULL;
    s_sortParam = 0;
    if (sel)
        for (i = 0; i < t->rows; i++)
            if (t->row[i].data == sel)
                t->selected = i;
    return 1;
}

/* @ 0x4bcc10  row i removed */
int gmrTableRemoveRow(GMPADDR *a, int i)
{
    GMRTABLE *t = rec(a);
    if (!t || i < 0 || i >= t->rows)
        return 0;
    freeRow(t, i);
    if (i < t->rows - 1)
        memmove(&t->row[i], &t->row[i + 1], (size_t)(t->rows - 1 - i) * sizeof(TROW));
    t->rows--;
    if (t->first > 0)
        t->first--;
    if (t->selected == t->rows)
        t->selected--;
    else if (t->rows < t->selected)
        return 0;
    if (t->vsb) {                   /* the bar's rows; its first row back by one when it was the removed last */
        int pos;
        gmrVsbSetCount(t->vsb, t->rows);
        pos = gmrVsbGetPos(t->vsb);
        if (pos == t->rows) {
            gmrVsbSetPos(t->vsb, pos - 1);
            return 1;
        }
        if (pos > t->rows)
            return 0;
    }
    return 1;
}

/* @ 0x4bccf0  every row removed */
int gmrTableClear(GMPADDR *a)
{
    GMRTABLE *t = rec(a);
    int i;
    if (!t)
        return 0;
    for (i = 0; i < t->rows; i++)
        freeRow(t, i);
    t->rows = 0;
    t->selected = 0;
    t->first = 0;
    if (t->vsb) {
        gmrVsbSetPos(t->vsb, 0);
        gmrVsbSetCount(t->vsb, 0);
    }
    return 1;
}

/* @ 0x4bd290  the inner rectangle: the left 6 % are the row marks' */
static void innerRect(GMPADDR *a, float *r)
{
    gmpGetRect(a, r);
    r[0] = (r[2] - r[0]) * 0.06f + r[0];
}

/* @ 0x4bcd70  the header (the row before the first shown) and the rows while their heights add up to at most 1 */
static void tableDraw(GMPADDR *self, GMRTABLE *t)
{
    const unsigned mask = (self->flags & GMPA_FOCUSED) ? 0xffffffu : 0xd0d0d0u;     /* d0d0d0 + 2f2f2f */
    unsigned alpha = gmpGetColor(self) >> 24;
    float wr[4], in[4], acc = 0.0f, y0, rule[4];
    int row;
    gmpGetRect(self, wr);
    innerRect(self, in);
    y0 = in[1];
    for (row = t->first - 1; row < t->rows; row++) {
        int head = row == t->first - 1;
        const TCELL *cells;
        float h, colAcc = 0.0f, x0 = in[0], y1;
        int c;
        if (head) {
            if (!t->head)
                continue;
            cells = t->head;
            h = t->headHeight;
        } else {
            cells = t->row[row].cells;
            h = t->row[row].height;
        }
        acc = acc + h;
        if (1.0f < acc)
            break;
        y1 = (in[3] - in[1]) * acc + in[1];
        for (c = 0; c < t->cols; c++) {
            const TCELL *cl = &cells[c];
            float x1, cell[4], px[4];
            unsigned col, lineCol;
            colAcc = colAcc + t->widths[c];
            x1 = (in[2] - in[0]) * colAcc + in[0];
            cell[0] = x0, cell[1] = y0, cell[2] = x1, cell[3] = y1;
            if (!cl->text) {                    /* 0x275 to the screen: {data, row, col, rect, selected} */
                GMRTBLDRAW d;
                d.data = head ? (void *)(intptr_t)t->head1c : t->row[row].data;
                d.row = row;
                d.col = c;
                memcpy(d.rect, cell, sizeof(d.rect));
                d.selected = row == t->selected;
                gmpGroupSendMsg(gmpGetGroup(self), 0x275, &d, self);
            } else {
                col = cl->color & ((row == t->selected || head) ? 0xffffffu : 0xd0d0d0u);
                lineCol = mask;
                if (!head) {
                    if (cl->flags & 0x400000) {
                        memcpy(rule, cell, sizeof(rule));
                        if (!(cl->fontFlags & 0x200000))
                            rule[3] = rule[3] - ((y1 - y0) - (float)fontLineHeight(cl->font) / (float)g_screenH) * 0.5f;
                        rule[3] = rule[3] - 0.0055f;
                        gmrRule(rule, alpha << 24 | col, 2, 0x400000);
                    }
                    lineCol = col;
                    if (cl->flags & 0x100000) {
                        memcpy(rule, cell, sizeof(rule));
                        rule[1] = rule[1] + 0.0055f;
                        gmrRule(rule, alpha << 24 | col, 2, 0x100000);
                    }
                }
                if (cl->span & 1)
                    cell[2] = in[2];
                r2dToScreen(cell, px);
                fontDrawTextF(cl->font, cl->text, px, cl->fontFlags, (lineCol & 0xffffffu) | alpha << 24);
            }
            x0 = x1;
        }
        if (head) {
            if (t->flags & 0x100000) {
                rule[0] = in[0], rule[1] = y0, rule[2] = in[2], rule[3] = y1 - 0.0055f;
                gmrRule(rule, (mask & 0xffffffu) | alpha << 24, 2, 0x400000);
            }
        } else if (t->flags2 & 1) {
            gmrArrowMark(alpha << 24 | 0xffffffu, (wr[0] + in[0]) * 0.5f, (y0 + y1) * 0.5f + 0.006f,
                         row == t->selected, 0, 0);
        }
        y0 = y1;
    }
    in[3] = in[3] - 0.0055f;
    if (t->flags & 0x400000)
        gmrRule(in, (mask & 0xffffffu) | alpha << 24, 2, 0x400000);
}

/* @ 0x4bd350  the row under the point (-1 none) */
static int hitRow(GMPADDR *a, GMRTABLE *t, const float *pt, int *row)
{
    float r[4], acc = 0.0f, y0, cell[4], colAcc;
    int i, c;
    *row = -1;
    gmpGetRect(a, r);
    y0 = r[1];
    if (1e-6f < t->headHeight) {
        acc = t->headHeight;
        y0 = (r[3] - r[1]) * t->headHeight + r[1];
    }
    for (i = t->first; i < t->rows; i++) {
        acc = acc + t->row[i].height;
        if (1.0f < acc)
            return 1;
        cell[1] = y0;
        y0 = (r[3] - r[1]) * acc + r[1];
        cell[3] = y0;
        cell[0] = r[0];
        colAcc = 0.0f;
        for (c = 0; c < t->cols; c++) {
            colAcc = colAcc + t->widths[c];
            cell[2] = (r[2] - r[0]) * colAcc + r[0];
            if (r2dPointInRect(cell, pt)) {
                *row = i;
                break;
            }
            cell[0] = cell[2];
        }
    }
    return 1;
}

/* @ 0x4bd2e0  a click: the row under the mouse selected (a sound, 0x7c with its number to the screen) */
static int clickRow(GMPADDR *a, GMRTABLE *t, const float *pt)
{
    int row;
    if (!hitRow(a, t, pt, &row))
        return 0;
    if (row >= 0 && t->selected != row) {
        t->selected = row;
        gmrPlaySound(2, a->nmb);
        gmpGroupSendMsg(gmpGetGroup(a), GMP_NOTIFY, &row, a);
    }
    return 1;
}

/* @ 0x4bbd80  GMR_Table */
int gmrTableProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    GMRTABLE *t = (GMRTABLE *)user;
    int res = 0, vis, row;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    if (msg != GMP_CREATE && resultsTableOwns(self)) {      /* the results page's own table (raceresults.c) */
        res = resultsTableProc(msg, from, param, user, self);
        if (msg == GMP_DESTROY) {
            freeTable(t);
            gmpSetUserData(self, NULL);
        }
        return res;
    }
    switch (msg) {
    case GMP_CREATE:                    /* 0x4bbddb */
        if (!(t = (GMRTABLE *)memCalloc(1, sizeof(GMRTABLE)))) {
            logLevel(0, "TABLE: No memory\n");
            return 0;
        }
        gmpSetUserData(self, t);
        gmpSetRect(self, s_full);
        gmpSetColor(self, 0xffffffffu);
        return 1;
    case GMP_DESTROY:                   /* 0x4bbe29 */
        freeTable(t);
        gmpSetUserData(self, NULL);
        return 1;
    case GMP_TIMER:
    case GMP_SET_USERDATA:
    case GMP_SET_FOCUS:
    case GMP_SET_COLOR:
    case GMP_TIMER_CLASS:
    case GMP_INIT_APP:                  /* 0x69 .. 0x6e, 0x70, 0x72: 1 */
    case GMP_TERM_APP:
    case GMP_INIT_MAP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
    case 0x70:
    case 0x72:
        return 1;
    case 0x71:                          /* the mouse over it / a right click: the focus, when selectable */
    case 0x74:
        if (self->flags & GMPA_SELECTABLE)
            gmpGroupSetFocus(gmpGetGroup(self), self);
        return 1;
    case 0x73:                          /* a left click: the focus and the row under the mouse */
        if (!(self->flags & GMPA_SELECTABLE) || !t || !param)
            return 0;
        gmpGroupSetFocus(gmpGetGroup(self), self);
        clickRow(self, t, (const float *)param);
        return 1;
    case 0x7a:                          /* a double click on the selected row: 0x7a to the screen */
        if (!t || !param)
            return 0;
        hitRow(self, t, (const float *)param, &row);
        if (row != t->selected)
            return 1;
        gmpGroupSendMsg(gmpGetGroup(self), 0x7a, NULL, self);
        return 1;
    case 0x8c: {                        /* the keys while it has the focus: up / down, PgUp first, PgDn last */
        const INPUTMAP *m = (const INPUTMAP *)param;
        if (!(self->flags & GMPA_SELECTABLE) || !t || !m)
            return 1;
        vis = gmrTableVisibleRows(self);
        if (inpFired(m, INP_UP)) {          /* (with a bar that steps, its step sound instead of the row's) */
            if (t->selected < 1)
                return 0;
            t->selected--;
            if (t->selected < t->first) {
                t->first = t->selected;
                if (!t->vsb || !gmrVsbStepUp(t->vsb))
                    gmrPlaySound(2, self->nmb);
            } else
                gmrPlaySound(2, self->nmb);
        } else if (inpFired(m, INP_DOWN)) {
            if (t->rows - 1 <= t->selected)
                return 0;
            t->selected++;
            if (vis + t->first <= t->selected) {
                t->first++;
                if (!t->vsb || !gmrVsbStepDown(t->vsb))
                    gmrPlaySound(2, self->nmb);
            } else
                gmrPlaySound(2, self->nmb);
        } else if (inpFired(m, INP_PGUP)) {
            t->selected = 0;
            t->first = 0;
            if (t->vsb)
                gmrVsbSetPos(t->vsb, 0);
            gmrPlaySound(2, self->nmb);
        } else if (inpFired(m, INP_PGDN)) {
            t->selected = t->rows - 1;
            t->first = t->rows - vis;
            if (t->vsb)
                gmrVsbSetPos(t->vsb, t->first);
            gmrPlaySound(2, self->nmb);
        } else {
            return 0;
        }
        gmpGroupSendMsg(gmpGetGroup(self), GMP_NOTIFY, &t->selected, self);
        return 1;
    }
    case 0x265:                         /* 0x4bbf4d */
        if (t)
            tableDraw(self, t);
        return 1;
    case 0x267:
    case 0x26f:
        gmpAnimColor(self, 3, 0, 0xff, 0.5f, 0, 1);
        return 1;
    case 0x268:
    case 0x270:
        gmpAnimColor(self, 3, 0xff, 0, 0.5f, 0, 1);
        return 1;
    case 0x274:                         /* the scroll bar moved: the first row shown */
        if (!param || !t)
            return 0;
        vis = gmrTableVisibleRows(self);
        row = t->first + *(const int *)param;
        if (row < 0)
            row = 0;
        if (t->rows - vis < row)
            row = t->rows - vis;
        t->first = row;
        return 1;
    }
    return 0;
}
