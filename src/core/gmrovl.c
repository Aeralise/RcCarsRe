/* The engine's message overlay '&MSG' 0x2711 (GMR_Messages, class procedure 0x47fb60, priority 0x63) and its desktop
 * '&DSK' 0x2712 (GMR_Desktop, 0x47e4b0, priority 0xe): the classes registered at _GM_INIT_INTERFACE_MSG / _DSK
 * (0x48ad2f / 0x48acf0), the addresses made by _GM_INIT_REND_SYS (0x48f350, gmrender.c), '&MSG' shown there.
 * research\graphics\rendering_pipeline.md section 18 "The message overlay".
 *
 * '&MSG' (record 0x9b4 bytes, the address's user data):
 *  - nine message slots of 255 characters (+0x000 + slot x 0x100), each with its colour (+0x900), flags (+0x924),
 *    time left (+0x948) and font (+0x96c), set by msgOverlaySet (0x47ff40) from the record's defaults: colour
 *    0xffffffff (+0x9a0), flags 0 (+0x994), 5 s (+0x9a4), the system font (+0x990). The slot comes from the call's
 *    flags: 0x40000 -> 1, 0x20000 -> 2, else 0; plus 3 for 0x400000, 6 for 0x200000. Slot k is drawn over the whole
 *    screen (0x480020) left / right / centred (k % 3) at the top / bottom / middle (k / 3);
 *  - a character grid (+0x9a8 rows of + 0x9b0 cells {char, colour}) written by msgOverlayPrint (0x47fe20) at a
 *    column (-1: right-aligned) and row (-1: the last); drawn (0x480100) as runs of one colour, cleared after each
 *    frame. The grid's size (0x480380): rows = the screen's width / the font cell's height, columns = its height /
 *    the cell's width (so both 16 with albet16: the original divides the other way round, which only shows with a
 *    font whose cells are not square);
 *  - GMP_RENDER (0x47fc51): only with the console variable ShowFPS set and not 0 (Config.gm has none, so a plain
 *    install draws nothing): the blink phase (+0x99c -= dt x 0.001; a slot with flag 0x80000 is drawn while the
 *    phase is above half of +0x998, which the phase that only falls never is), the slots drawn and their time
 *    counted down (0: the slot emptied), the grid drawn and cleared. Without ShowFPS the slots keep their time.
 *  - GMP 0x84 (the screen's size changed): the grid made again.
 * Writers in the original: the game system's ShowFPS lines (0x4a3d4c: slot 3 "FPS ... TRS ... P/S", slot 0
 * "P/F ... VVM ... T/F", grid row 1 " TVM ..."), GLEX Message (0x4e1fc0), 0x483991 "FreeSnd:%d" (slot 1), the
 * distance lag of mode 10 (0x4ead6c, grid row 5) and raceDebugDraw (0x4eb06e).
 *
 * '&DSK': {font, texture, text[256], sprite flags, rect = the whole screen}; drawn as a group member
 * (GMP_RENDER_ITEM): the texture as a sprite with the address's colour, the text centred in white (0x110001). Its
 * setter 0x47e6c0 is called once by the original (0x48c9b2: no texture, no text), and the screen that holds it is
 * the root screen 0x4c8940 (shown there unless -dev, the console '&CON' otherwise), so it never draws anything.
 *
 * Interim:
 *  - the game system's ShowFPS lines are written by the overlay's own render (the original: GSYS 0x4a3c90 case 3,
 *    not rebuilt); only the frame rate is the rebuild's (g_gmp.fps); the frame's three phase times, the polygon,
 *    vertex and texture memory counters (0x148fc74 .., 0x1476518 ..) are not kept by the rebuild and show 0;
 *  - '&DSK' is in no group: the root screen 0x4c8940 is not rebuilt (the main menu is pushed directly, gmevent.c);
 *  - the console '&CON' (0x47d2c0) is not rebuilt. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rhw.h"
#include "font.h"
#include "tex.h"
#include "gamefont.h"
#include "gmrovl.h"

#define MSG_SLOTS 9

typedef struct MSGCELL {            /* 8 bytes */
    char ch;
    unsigned color;
} MSGCELL;

typedef struct MSGOVL {             /* 0x9b4 bytes in the original */
    char text[MSG_SLOTS][0x100];    /* +0x000 */
    unsigned color[MSG_SLOTS];      /* +0x900 */
    unsigned flags[MSG_SLOTS];      /* +0x924 */
    float time[MSG_SLOTS];          /* +0x948 */
    FONT *font[MSG_SLOTS];          /* +0x96c */
    FONT *defFont;                  /* +0x990 */
    unsigned defFlags;              /* +0x994 */
    float blinkPeriod;              /* +0x998 1 */
    float blinkPhase;               /* +0x99c 0 */
    unsigned defColor;              /* +0x9a0 0xffffffff */
    float defTime;                  /* +0x9a4 5 */
    MSGCELL **rows;                 /* +0x9a8 */
    int nRows;                      /* +0x9ac */
    int nCols;                      /* +0x9b0 */
} MSGOVL;

typedef struct DSKREC {             /* 0x11c bytes */
    FONT *font;                     /* +0x000 */
    TEXTURE *tex;                   /* +0x004 */
    char text[0x100];               /* +0x008 */
    unsigned spriteFlags;           /* +0x108 */
    float rect[4];                  /* +0x10c */
} DSKREC;

static const float s_full[4] = {0.0f, 0.0f, 1.0f, 1.0f};       /* 0x564830 */

GMPADDR *g_msgAddr;                 /* 0x148fe28 '&MSG' */
GMPADDR *g_dskAddr;                 /* 0x148fe24 '&DSK' */

/* @ 0x480380  the grid's size from the font's cell and the screen */
static int gridSize(const FONT *f, int *rows, int *cols)
{
    float r[4] = {0.0f, 0.0f, 0.0f, 0.0f};
    if (!rows || !cols || !f)
        return 0;
    r2dToScreen(s_full, r);
    if (r[0] == r[2] || r[1] == r[3] || !f->cellW || !f->cellH)
        return 0;
    *rows = (int)((r[2] - r[0]) / (float)f->cellH);
    *cols = (int)((r[3] - r[1]) / (float)f->cellW);
    return 1;
}

/* @ 0x4802b0  the grid made (rows of cells, one block). 0 (and the record freed, as the original) on failure */
static int gridMake(MSGOVL *m)
{
    int i;
    if (!m->defFont)
        m->defFont = g_sysFont;
    if (!gridSize(m->defFont, &m->nRows, &m->nCols) || m->nRows <= 0 || m->nCols <= 0)
        m->nRows = m->nCols = 1;    /* (rebuild only: no font or screen yet) */
    m->rows = (MSGCELL **)memCalloc(1, (size_t)m->nRows * sizeof(MSGCELL *));
    if (!m->rows) {
        memFree(m);
        return 0;
    }
    m->rows[0] = (MSGCELL *)memCalloc(1, (size_t)m->nRows * (size_t)m->nCols * sizeof(MSGCELL));
    if (!m->rows[0]) {
        memFree(m->rows);
        memFree(m);
        return 0;
    }
    for (i = 1; i < m->nRows; i++)
        m->rows[i] = m->rows[0] + i * m->nCols;
    return 1;
}

/* @ 0x480450 */
static void gridFree(MSGOVL *m)
{
    if (!m || !m->rows)
        return;
    if (m->rows[0]) {
        memFree(m->rows[0]);
        m->rows[0] = NULL;
    }
    memFree(m->rows);
    m->rows = NULL;
}

/* @ 0x480020  slot k over the whole screen (minus one pixel at the right and bottom) */
static void slotDraw(MSGOVL *m, int k)
{
    static const unsigned align[MSG_SLOTS] = {0, FONT_RIGHT, FONT_HCENTER, FONT_BOTTOM, FONT_BOTTOM | FONT_RIGHT,
                                              FONT_BOTTOM | FONT_HCENTER, FONT_VCENTER, FONT_VCENTER | FONT_RIGHT,
                                              FONT_VCENTER | FONT_HCENTER};
    FONT *f = m->font[k] ? m->font[k] : g_sysFont;
    float r[4];
    r2dToScreen(s_full, r);
    r[2] -= 1.0f;
    r[3] -= 1.0f;
    fontDrawTextF(f, m->text[k], r, align[k], m->color[k]);
}

/* @ 0x480100  the grid's runs of one colour, each from its cell's place to the screen's right / bottom */
static void gridDraw(MSGOVL *m)
{
    static char run[0x80];          /* 0x147feb8 */
    float cw, ch, y, r[4], s[4];
    int row, col, n;
    memset(run, 0, sizeof(run));
    if (!m->defFont)
        m->defFont = g_sysFont;
    if (!m->rows || !m->defFont)
        return;
    cw = (s_full[2] - s_full[0]) / (float)m->nCols;
    ch = (s_full[3] - s_full[1]) / (float)m->nRows;
    y = s_full[1];
    for (row = 0; row < m->nRows; row++, y += ch) {
        col = 0;
        while (col < m->nCols) {
            unsigned color;
            while (col < m->nCols && !m->rows[row][col].ch)
                col++;
            if (col >= m->nCols)
                break;
            r[0] = (float)col * cw + s_full[0];
            r[1] = y;
            r[2] = s_full[2];
            r[3] = s_full[3];
            color = m->rows[row][col].color;
            for (n = 0; col < m->nCols && m->rows[row][col].ch && m->rows[row][col].color == color &&
                        n < (int)sizeof(run) - 1; col++)     /* (rebuild only: the run's bound) */
                run[n++] = m->rows[row][col].ch;
            run[n] = 0;
            r2dToScreen(r, s);
            s[2] -= 1.0f;
            s[3] -= 1.0f;
            fontDrawTextF(m->defFont, run, s, 0, color);
        }
    }
}

static MSGOVL *msgRec(GMPADDR *a)
{
    if (!a || a->id != GMP_FOURCC('&', 'M', 'S', 'G'))
        return NULL;
    return (MSGOVL *)a->user;
}

/* @ 0x47ff40  a message into the slot the flags choose (printf format, at most 255 characters) */
void msgOverlaySet(GMPADDR *a, unsigned flags, const char *fmt, ...)
{
    MSGOVL *m = msgRec(a);
    char buf[0x100];
    va_list ap;
    int k = 0;
    if (!m || !fmt)
        return;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    if (flags & 0x40000)
        k = 1;
    else if (flags & 0x20000)
        k = 2;
    if (flags & 0x400000)
        k += 3;
    else if (flags & 0x200000)
        k += 6;
    strncpy(m->text[k], buf, 0xff);
    m->color[k] = m->defColor;
    m->flags[k] = m->defFlags;
    m->time[k] = m->defTime;
    m->font[k] = m->defFont;
}

/* @ 0x47fe20  a line into the grid at (col, row): col -1 right-aligned, row -1 the last row; cut at the row's end */
void msgOverlayPrint(GMPADDR *a, int col, int row, unsigned color, const char *fmt, ...)
{
    MSGOVL *m = msgRec(a);
    char buf[0x100];
    va_list ap;
    int len, i;
    if (!m || !fmt || !m->rows)
        return;
    va_start(ap, fmt);
    _vsnprintf(buf, sizeof(buf) - 1, fmt, ap);
    va_end(ap);
    buf[sizeof(buf) - 1] = 0;
    len = (int)strlen(buf);
    if (col == -1) {
        col = m->nCols - len;
        if (col < 1)
            col = 0;
    }
    if (row == -1)
        row = m->nRows - 1;
    if (col < 0 || col >= m->nCols || row < 0 || row >= m->nRows)
        return;
    for (i = 0; i < len && i < m->nCols - col; i++) {
        m->rows[row][col + i].ch = buf[i];
        m->rows[row][col + i].color = color;
    }
}

/* the game system's ShowFPS lines (interim place: GSYS 0x4a3c90 case 3, 0x4a3d4c; see the head) */
static void fpsLines(GMPADDR *self)
{
    msgOverlaySet(self, 0x410000, "FPS:%5.1f TRS:%4.1f+%4.1f+%4.1f=%4.1fms P/S:%6.1fK ", (double)g_gmp.fps,
                  0.0, 0.0, 0.0, 0.0, 0.0);
    msgOverlaySet(self, 0x110000, "P/F:%4.1fK VVM:%5.2fM(%5.2fM) T/F:%5.2fM", 0.0, 0.0, 0.0, 0.0);
    msgOverlayPrint(self, 0, 1, 0xffffffffu, "         TVM:%5.2fM(%5.2fM)", 0.0, 0.0);
}

/* @ 0x47fb60  GMR_Messages */
int gmrMessagesProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    MSGOVL *m = (MSGOVL *)user;
    int res = 0, v, k;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
        m = (MSGOVL *)memCalloc(1, sizeof(MSGOVL));
        if (!m)
            return 0;
        m->defColor = 0xffffffffu;
        m->defTime = 5.0f;
        m->blinkPeriod = 1.0f;
        m->blinkPhase = 0.0f;
        m->defFont = g_sysFont;
        gmpSetUserData(self, m);
        gmpSetRect(self, s_full);
        return gridMake(m) ? 1 : 0;
    case GMP_DESTROY:
        gridFree(m);
        gmpSetUserData(self, NULL);
        memFree(m);
        return 1;
    case GMP_RENDER:
        if (!m || !cfgGetInt(NULL, "ShowFPS", &v) || !v)
            return 1;
        fpsLines(self);             /* (interim place, see the head) */
        m->blinkPhase -= g_gmp.dt * 0.001f;
        for (k = 0; k < MSG_SLOTS; k++) {
            if (!m->text[k][0])
                continue;
            if (!(m->flags[k] & 0x80000) || m->blinkPeriod * 0.5f < m->blinkPhase)
                slotDraw(m, k);
            m->time[k] -= g_gmp.dt;
            if (m->time[k] < 0.0f)
                m->text[k][0] = 0;
        }
        gridDraw(m);
        if (m->rows && m->rows[0])
            memset(m->rows[0], 0, (size_t)m->nRows * (size_t)m->nCols * sizeof(MSGCELL));
        return 1;
    case 0x84:                      /* the screen's size changed */
        gridFree(m);
        gridMake(m);
        return 1;
    case GMP_SET_USERDATA:
    case GMP_TIMER_CLASS:
    case GMP_TERM_APP:
    case GMP_TERM_MAP:
    case GMP_INIT:
    case GMP_TERM:
        return 1;
    case GMP_INIT_APP:              /* (0x47fc40: 1 either way) */
    case GMP_INIT_MAP:
        return 1;
    }
    return 0;
}

/* @ 0x47e6c0  the desktop's picture (a texture name, NULL: none), text (NULL: none) and sprite flags */
void dskSet(GMPADDR *a, const char *tex, const char *text, unsigned spriteFlags)
{
    DSKREC *d;
    TEXTURE *t;
    if (!a || a->id != GMP_FOURCC('&', 'D', 'S', 'K') || !(d = (DSKREC *)a->user))
        return;
    gmpStopColorAnim(a);
    d->spriteFlags = spriteFlags;
    if (text) {
        strncpy(d->text, text, 0xff);
        d->text[0xff] = 0;
    } else {
        d->text[0] = 0;
    }
    if (!tex) {
        d->tex = NULL;
        return;
    }
    t = texFind(tex);
    if (t && texLoad(t, NULL))
        d->tex = t;
}

/* @ 0x47e4b0  GMR_Desktop */
int gmrDesktopProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    DSKREC *d = (DSKREC *)user;
    int res = 0;
    float r[4];
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
        d = (DSKREC *)memCalloc(1, sizeof(DSKREC));
        if (!d)
            return 0;
        d->font = g_sysFont;
        memcpy(d->rect, s_full, sizeof(d->rect));
        gmpSetColor(self, 0xffffffffu);
        gmpSetUserData(self, d);
        gmpSetRect(self, s_full);
        return 1;
    case GMP_DESTROY:
        memFree(d);
        gmpSetUserData(self, NULL);
        return 1;
    case GMP_RENDER_ITEM:
        if (!d)
            return 1;
        if (d->tex)
            r2dSprite(d->rect, d->tex, gmpGetColor(self), d->spriteFlags, NULL);
        r2dToScreen(d->rect, r);
        fontDrawTextF(d->font, d->text, r, 0x110001, 0xffffffffu);
        return 1;
    case 4:
    case 0x64:
    case 0x6a:
    case 0x6c:
    case 0x6d:
    case 0x6e:
    case 0x84:
    case 0x69:                      /* (0x47e630: messages 4, 0x64, 0x69 .. 0x6e and 0x84 answer 1, the others 0) */
    case 0x6b:
        return 1;
    }
    return 0;
}

/* the addresses (the part of 0x48f350): '&DSK' and '&MSG' with flags 0x2002, '&MSG' shown */
int gmrOverlayCreate(void)
{
    g_dskAddr = gmpCreateAddress(GMP_FOURCC('&', 'D', 'S', 'K'), 0x2712, 0x2002, NULL, NULL, -1);
    g_msgAddr = gmpCreateAddress(GMP_FOURCC('&', 'M', 'S', 'G'), 0x2711, 0x2002, NULL, NULL, -1);
    if (!g_dskAddr || !g_msgAddr)
        return 0;
    gmpShowAddress(g_msgAddr, 1);
    return 1;
}

void gmrOverlayTerm(void)
{
    g_dskAddr = g_msgAddr = NULL;   /* (0x48f4a0: the pointers cleared; the addresses go with the system) */
}
