/* The chat console (class '&CHA' 0x26434841, handler 0x4ad370) and the race's automatic chat lines (0x4ad250):
 * "%s is trying to swim", "%s is over the edge", "%s finished %s lap", "%s finished the race", ...
 *
 * The store (0x149e528; class message 0x69): a ring of 0x65 messages of 0x54 bytes {text 0x40, split + 0x40,
 * colour 1 + 0x44, colour 2 + 0x48, age + 0x4c, priority + 0x50}, first 0x149e480, count 0x149e524 (at most 100).
 * 0x4ad250(priority, text id, ...) formats the language string and appends it (0x4adcd0 -> 0x4adcf0: split 0,
 * both colours white); every frame the class adds the frame time to every message's age (message 100).
 * A widget (user data 0x3c bytes) keeps a ring of entries (0x60 bytes: time left, total time, message, up to 10
 * wrapped lines) of the messages it shows: each frame (GMP_TIMER) it takes the store's new messages whose priority
 * is not above its own (0x4aec90 -> 0x4ade00; in the fading mode only messages younger than 5 s), wraps them by
 * characters to its width (0x4ae200) and ages its entries (0x4aed80).
 *
 * The race's widget (0x4a5f60): address 0x2719, rectangle {0.025, 0.43333, 0.525, 0.71667} of the screen (the
 * sliders dlgMAIN chatRaceX0 / Y0 / SX / SY give the same and are overwritten by 0x4ada70), priority = config
 * Player / AutoChatPrior (default 1, 0x4e27d0), font Smash20 with flags 0x100001, 5 messages, 5 lines, mode
 * 0x10200, not framed. Mode 0x10200 (0x4ae710): the lines top-aligned from the oldest entry, white with the
 * widget's alpha; an entry lives 5 s (0x56d310), the oldest one 4 / 3 / 2 / 1 s in all when 2 / 3 / 4 / 5 or more
 * are shown; in its last quarter second its first line fades and the lines scroll up by its height.
 * Who a line is shown for (0x4a4dc0(car, 1, 1) at every call site): any AI's or player's car, in the game modes
 * 1, 4 and 5 only; there is no distance test.
 *
 * The menus' boxes (the lobby pages, the network results page): mode 0x10000, framed - drawn by the dialog's 0x265
 * (an unframed widget by 0x16) through 0x4ae2e0: the message box's panel around the rectangle, the newest lines
 * that fit (0x4ade00's view), no fading. A widget of the race screen is drawn only while the race screen is the
 * top one (0x4ad4d0 / 0x4ad78b).
 *
 * Interim / not rebuilt: the insertion at the front (flags 0x1000000), the scroll bar '&VSB' 0x4adb40 / 0x4ae0a0
 * and the scroll message 0x274. The class is registered and the store made by chatCreate (the original: 0x4a3600
 * and the class message 0x69). Modern: the text follows RcCarsRe.ini UiScale like every other text. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include "gm.h"
#include "gmp.h"
#include "mem.h"
#include "rhw.h"
#include "font.h"
#include "gamefont.h"
#include "players.h"
#include "chat.h"
#include "modern.h"
#include "gmnet.h"
#include "netface.h"
#include "luamod.h"
#include "luafx.h"
#include "race.h"
#include "racelogic.h"
#include "gmrdlg.h"

#define GMR_CHA GMP_FOURCC('&', 'C', 'H', 'A')
#define CHAT_MSGS 0x65

typedef struct CHATMSG {            /* 0x54 bytes */
    char text[0x40];                /* +0x00 (0x3c characters copied) */
    int split;                      /* +0x40 the characters before it are drawn with color1 */
    unsigned color1, color2;        /* +0x44 / +0x48 */
    float age;                      /* +0x4c seconds in the store */
    int prio;                       /* +0x50 */
} CHATMSG;

typedef struct CHATENT {            /* 0x60 bytes */
    float time;                     /* +0x00 seconds left */
    float total;                    /* +0x04 */
    int msg;                        /* +0x08 the message's index in the store */
    int lineStart[10];              /* +0x0c */
    int lineLen[10];                /* +0x34 */
    int nLines;                     /* +0x5c */
} CHATENT;

typedef struct CHAT {               /* 0x3c bytes */
    GMPADDR *bar;                   /* +0x00 the scroll bar (not rebuilt: NULL) */
    unsigned flags;                 /* +0x04 0xff00: 0x200 fading; 0xff0000: 0x10000 top-aligned; 0xff000000: 0 new
                                     * entries at the end */
    unsigned fontFlags;             /* +0x08 */
    int cap;                        /* +0x0c entries (the messages asked for + 1) */
    int lines;                      /* +0x10 */
    int first, firstLine;           /* +0x14 / +0x18 */
    int view, viewLine;             /* +0x1c / +0x20 the first line drawn */
    int count;                      /* +0x24 */
    CHATENT *ent;                   /* +0x28 */
    FONT *font;                     /* +0x2c */
    unsigned bg;                    /* +0x30 0x7f000020 */
    int prior;                      /* +0x34 */
    int framed;                     /* +0x38 */
} CHAT;

static CHATMSG *s_store;            /* 0x149e528 */
static int s_start;                 /* 0x149e480 */
static int s_count;                 /* 0x149e524 */
static const float s_life[5] = {5.0f, 4.0f, 3.0f, 2.0f, 1.0f};     /* 0x56d310 */
static int s_classDone;
GMPADDR *g_chatRace;                /* 0x149afc4 */

/* the test of 0x4ade00 / 0x4aec90 / 0x4ad950: message i is one of the store's */
static int msgIn(int i)
{
    int end;
    if (i < s_start)
        return i + CHAT_MSGS < s_start + s_count;
    end = s_start + s_count;
    if (end > 100)
        end = CHAT_MSGS;
    return i < end;
}

/* entry e is one of the widget's (the test of 0x4ae710 / 0x4aeb70 / 0x4aed80) */
static int entIn(const CHAT *w, int e)
{
    if (e < w->first)
        return w->cap + e < w->first + w->count;
    return e < w->first + w->count;
}

static GMPADDR *s_live[8];          /* (modern) the chat widgets that exist: a new line reaches them at once */
static int chatPullNow(void);

/* @ 0x4adcf0  a message into the store; the oldest goes when 100 are kept */
static int chatStore(const char *text, int split, unsigned color1, unsigned color2, int prio)
{
    CHATMSG *m;
    if (!s_store || s_start < 0 || s_start >= CHAT_MSGS || s_count < 0 || s_count >= CHAT_MSGS)
        return 0;
    m = &s_store[((s_count - 1 + s_start) % CHAT_MSGS + 1) % CHAT_MSGS];
    strncpy(m->text, text, 0x3c);
    m->text[0x3c] = 0;              /* (rebuild only: the original leaves a 0x3c-character text unterminated) */
    m->split = split;
    m->color1 = color1;
    m->color2 = color2;
    m->age = 0.0f;
    m->prio = prio;
    if (s_count == 100)
        s_start = (s_start + 1) % CHAT_MSGS;
    else
        s_count++;
    chatPullNow();          /* (modern: the widgets take it in this frame, not at their next GMP_TIMER only - the
                             * lobby's boxes were seen to wait for a page change) */
    return 1;
}

typedef struct CHATNET {            /* net id 6 (0x149e4d8 / 0x149e488): 0x4c bytes */
    char text[0x3c];                /* +0x00 */
    int split;                      /* +0x3c */
    int color1;                     /* +0x40 */
    int color2;                     /* +0x44 */
    int prio;                       /* +0x48 */
} CHATNET;

/* the network modes 7 / 8: the line to everybody, this machine too (net id 6, 0x492090(-1, 6, .., 0x4c, 0)); it
 * comes back through G_IF's 0x3ef (chatStoreNet) */
static int chatToNet(const char *text, int split, int color1, int color2, int prio)
{
    CHATNET m;
    int mode = gsGetMode();
    if (mode != 7 && mode != 8)
        return 0;
    memset(&m, 0, sizeof(m));
    strncpy(m.text, text, sizeof(m.text) - 1);
    m.split = split;
    m.color1 = color1;
    m.color2 = color2;
    m.prio = prio;
    gmNetSend0(NET_TO_ALL, 6, &m, sizeof(m), 0);
    return 1;
}

/* G_IF 0x3ef (0x4dd530): a network chat line into the store */
void chatStoreNet(const void *data, unsigned size, const void *sender)
{
    CHATNET m;
    int i;
    if (!data || size < sizeof(m))
        return;
    memcpy(&m, data, sizeof(m));
    m.text[sizeof(m.text) - 1] = 0;         /* (rebuild only) */
    for (i = 1; i < g_netRecCount; i++)     /* (modern, 2027-01-02: a line of a game with other letters in this one's) */
        if (sender && g_netRec[i].player == sender && g_netRec[i].cp && g_netRec[i].cp != (int)langCodePage()) {
            char t[sizeof(m.text)];
            int k = m.split > 0 && m.split < (int)sizeof(m.text) ? m.split : 0;
            netFaceText((unsigned)g_netRec[i].cp, m.text, k, t, sizeof(t));
            m.split = k ? (int)strlen(t) : m.split;
            netFaceText((unsigned)g_netRec[i].cp, m.text + k, (int)sizeof(m.text), t + (k ? m.split : 0),
                        (int)sizeof(t) - (k ? m.split : 0));
            memcpy(m.text, t, sizeof(m.text));
            break;
        }
    logLevel(5, "CHAT (network): %s\n", m.text);
    chatStore(m.text, m.split, (unsigned)m.color1, (unsigned)m.color2, m.prio);
    luaEvChat(m.text, m.split);             /* (modern Lua: onChat, read only) */
}

/* modern (server features): a line only on this machine (the server's notices, command answers) */
void chatLocal(const char *text, unsigned colour)
{
    chatStore(text, 0, colour, colour, 0);
}

static int chatTake(GMPADDR *a, CHAT *w, int msg);

/* modern (the in-race chat's history key): the store's last five lines shown again in the race chat */
void chatShowHistory(void)
{
    CHAT *w;
    int i, n, k;
    if (!g_chatRace || !(w = (CHAT *)g_chatRace->user) || !s_store || s_count <= 0)
        return;
    n = s_count < 5 ? s_count : 5;
    for (k = n; k > 0; k--) {
        i = (s_start + s_count - k) % CHAT_MSGS;
        s_store[i].age = 0.0f;
        chatTake(g_chatRace, w, i);
    }
}

/* @ 0x4addf0  the store emptied (the lobby's start) */
void chatClearStore(void)
{
    s_count = 0;
}

/* @ 0x4ad250  an automatic chat line: the language string `id` as the format (0x401800), into the store with
 * the priority (0x4adcd0: no split, white); in the network modes 7 / 8 sent to everybody instead (0x492090). */
void chatLine(int prio, unsigned id, ...)
{
    char text[0x100];
    const char *fmt;
    va_list ap;
    if (!id)
        return;
    fmt = crsConvertPtr(id);
    if (!fmt)
        return;
    va_start(ap, id);
    _vsnprintf(text, sizeof(text) - 1, fmt, ap);
    va_end(ap);
    text[sizeof(text) - 1] = 0;
    logLevel(5, "CHAT: %s\n", text);            /* (rebuild only) */
    if (chatToNet(text, 0, -1, -1, prio))
        return;
    chatStore(text, 0, 0xffffffffu, 0xffffffffu, prio);
}

/* @ 0x4ad2e0  a chat line with its split (the coloured name's length) and colour: the format a game string or text;
 * in the network modes sent to everybody */
int chatSend(int prio, int split, int colour, const char *fmt, ...)
{
    char text[0x100];
    const char *f;
    va_list ap;
    if (!fmt)
        return 0;
    f = crsConvertPtr((UINT_PTR)fmt);
    va_start(ap, fmt);
    _vsnprintf(text, sizeof(text) - 1, f ? f : "", ap);
    va_end(ap);
    text[sizeof(text) - 1] = 0;
    if (chatToNet(text, split, colour, -1, prio))
        return 1;
    return chatStore(text, 0, (unsigned)colour, (unsigned)colour, prio);
}

/* @ 0x4e8850  a network player's chat colour (the table 0x571a68, 10 colours), else white */
unsigned chatColourOf(int i)
{
    static const unsigned c[10] = {0xf54545, 0xf5b515, 0x1cff1c, 0xffff, 0xb5b33b, 0x8368b3, 0xb5a1, 0x4343ff,
                                   0xff48ff, 0xffff23};
    return (unsigned)i < 10 ? c[i] : 0xffffff;
}

/* @ 0x4a4dc0  whether a car's event makes a chat line: in the game modes 1, 4 and 5, for an AI's car (car data
 * + 0x50 = 1) when forAi, for a player's (0) when forPlayer. Interim: the network modes 7 / 8 (car data + 0x7f8). */
int chatGate(int carType, int forAi, int forPlayer)
{
    int mode = gsGetMode();
    if ((mode == 7 || mode == 8) && g_modern.netRaceMessages)
        return forPlayer && carType == 0;   /* (modern NetRaceMessages: in the network race the lines of this
                                             * machine's own car, sent to everybody by chatToNet; the others' come
                                             * from their machines, so none twice) */
    if (mode != 1 && mode != 4 && mode != 5)
        return 0;
    if (forAi && carType == 1)
        return 1;
    if (forPlayer && carType == 0)
        return 1;
    return 0;
}

/* @ 0x4adc30  the lines that fit: the rectangle's height over the font's line height, at most the widget's */
static int chatVisible(GMPADDR *a, const CHAT *w)
{
    float r[4], h;
    int n;
    gmpGetRect(a, r);
    h = (float)fontLineHeight(w->font) / (float)g_screenH;
    if (!(h > 1e-06f))
        return 0;
    n = (int)((r[3] - r[1]) / h + 0.5f);
    return n < w->lines ? n : w->lines;
}

/* @ 0x4aeb70 (forwards)  the lines from a position to the end of the widget's entries */
static int chatLinesFrom(const CHAT *w, int e, int line)
{
    int n = 0;
    if (!w->ent || !w->count || !entIn(w, e))
        return 0;
    while (entIn(w, e)) {
        line++;
        if (w->ent[e].nLines <= line) {
            line = 0;
            e++;
            if (e == w->cap)
                e = 0;
        }
        n++;
    }
    return n;
}

/* @ 0x4ae200  the entry's lines: the message cut, character by character, where the next character would pass
 * the width (a fraction of the screen's); at most 10 lines */
static int chatWrap(CHATENT *e, const FONT *font, unsigned fontFlags, float width)
{
    const char *text;
    int len, maxW, i;
    if (!e || !font)
        return 0;
    e->lineStart[0] = 0;
    e->lineLen[0] = 0;
    e->nLines = 1;
    text = s_store[e->msg].text;
    len = (int)strlen(text);
    maxW = (int)((float)g_screenW * width + 0.5f);
    for (i = 0; i < len; i++) {
        int cur = e->nLines - 1;
        if (maxW < fontTextWidthN(font, text + e->lineStart[cur], e->lineLen[cur] + 1, fontFlags)) {
            if (e->nLines == 10)
                return 1;
            e->lineStart[e->nLines] = i;
            i--;
            e->lineLen[e->nLines] = 0;
            e->nLines++;
        } else
            e->lineLen[cur]++;
    }
    return 1;
}

/* @ 0x4ade00  a store message becomes an entry of the widget: when its priority is not above the widget's and
 * (in the fading modes) it is younger than 5 s; the oldest entry goes when the ring is full. Interim: only the
 * placement of flags 0xff000000 = 0 (at the end) with mode 0x200 (the view stays at the first entry). */
static int chatTake(GMPADDR *a, CHAT *w, int msg)
{
    CHATENT *e;
    float r[4];
    int idx;
    if (!s_store || s_count <= 0 || !msgIn(msg) || !w->cap)
        return 0;
    if ((w->flags & 0xff00) && !(s_store[msg].age < s_life[0]))
        return 0;
    if (s_store[msg].prio > w->prior)
        return 0;
    if (w->flags & 0xff000000u)
        return 0;
    idx = (w->count + w->first) % w->cap;
    if (w->count == w->cap - 1) {
        w->firstLine = 0;
        w->first = (w->first + 1) % w->cap;
    } else
        w->count++;
    e = &w->ent[idx];
    e->msg = msg;
    e->total = s_life[0];
    e->time = s_life[0];
    gmpGetRect(a, r);
    chatWrap(e, w->font, w->fontFlags, r[2] - r[0]);
    if ((w->flags & 0xff00) == 0x200) {
        w->view = w->first;
        w->viewLine = w->firstLine;
    } else {                        /* 0x4adeb9: the other modes - the view on the new entry's last line, then back
                                     * by the lines that fit less one, not before the first entry's first line (the
                                     * box shows its newest lines) */
        int vis = chatVisible(a, w), k;
        w->view = idx;
        w->viewLine = e->nLines - 1;
        for (k = 0; k < vis - 1; k++) {
            if (w->view == w->first && w->viewLine == 0)
                break;
            if (--w->viewLine < 0) {
                if (--w->view == -1)
                    w->view = w->cap - 1;
                w->viewLine = w->ent[w->view].nLines - 1;
            }
        }
    }
    return 1;                       /* (then the scroll bar 0x4ae0a0, not rebuilt) */
}

/* @ 0x4aec90  the store's messages after the widget's last entry (all of them when it has none) are offered */
static int chatPull(GMPADDR *a, CHAT *w)
{
    int i;
    if (!s_count)
        return 1;
    if (!s_store)
        return 0;
    i = s_start;
    if (w->count) {
        if (w->flags & 0xff000000u)
            return 0;
        i = (w->ent[(w->first - 1 + w->count) % w->cap].msg + 1) % CHAT_MSGS;
    }
    while (s_count > 0 && msgIn(i)) {
        chatTake(a, w, i);
        i = (i + 1) % CHAT_MSGS;
    }
    return 1;
}

/* @ 0x4aed80  the entries' time; the expired ones at the front go and the view follows; in mode 0x200 the oldest
 * entry's whole life is 5 / 4 / 3 / 2 / 1 s by the number of entries (0x56d310 ..), never less than 0.25 s left
 * at the change */
static int chatTick(CHAT *w, float dt)
{
    int alive = -1, dead = w->count, i;
    if (!(w->count < w->cap))
        return 0;
    if (!w->count)
        return 1;
    if (w->flags & 0xff000000u)
        return 0;
    for (i = 0; i < w->count; i++) {
        int idx = (w->first + i) % w->cap;
        w->ent[idx].time = w->ent[idx].time - dt;
        if (alive == -1 && w->ent[idx].time > 0.0f) {
            alive = idx;
            dead = i;
        }
    }
    if (dead) {
        w->count -= dead;
        w->first = alive != -1 ? alive : 0;
        if (!w->count) {
            w->view = w->first;
            w->viewLine = w->firstLine;
        } else
            while (!entIn(w, w->view)) {
                w->viewLine++;
                if (w->ent[w->view].nLines <= w->viewLine) {
                    w->viewLine = 0;
                    w->view++;
                    if (w->view == w->cap)
                        w->view = 0;
                }
            }
    }
    if ((w->flags & 0xff00) == 0x200) {
        CHATENT *e = &w->ent[w->first];
        float q = s_life[0] * 0.05f, gone = e->total - e->time;
        if (q < e->time) {
            int k = w->count - 1;
            if (k > 4)
                k = 4;
            if (k < 0)                  /* (never: an entry with time left is counted) */
                k = 0;
            if (q <= s_life[k] - gone)
                q = s_life[k] - gone;
            e->time = q;
            e->total = s_life[k];
        }
    }
    return 1;
}

/* @ 0x4ae710  the draw of mode 0x10200: from the view position, a line per row downwards from the rectangle's
 * top. f = the first entry's time left x 20 / 5 s, at most 1: its first line has the alpha x f, and
 * lines x (1 - f) rows have scrolled out above the top (so as many more are drawn below). Each line is drawn in
 * its row's rectangle (the first bottom-aligned, flag 0x200000), in two pieces: up to the message's split with
 * colour 1, the rest with colour 2. */
static int chatDraw(GMPADDR *a, CHAT *w)
{
    unsigned alpha, ff;
    float px[4], rect[4], f, lineHf, y;
    double st;
    int lineH, nVis, nAvail, n, shift, ce, cl, i;
    if ((w->flags & 0xff00) != 0x200 || (w->flags & 0xff000000u) || (w->flags & 0xff0000) != 0x10000 || w->bar ||
        w->count <= 0 || !entIn(w, w->view))
        return 0;
    alpha = gmpGetColor(a) >> 24;
    ff = w->fontFlags & 0xffcfffffu;
    lineH = fontLineHeight(w->font);
    gmpGetRect(a, rect);
    r2dToScreen(rect, px);
    nVis = chatVisible(a, w);
    nAvail = chatLinesFrom(w, w->view, w->viewLine);
    f = w->ent[w->view].time * 20.0f / s_life[0];
    if (f < 0.0f)
        f = 0.0f;
    else if (f > 1.0f)
        f = 1.0f;
    st = (double)w->ent[w->view].nLines * (1.0f - f);
    n = (int)(st + 1.0f) + nVis;
    lineHf = (float)lineH;
    shift = -(int)(lineHf * st + 0.5f);
    if (nAvail < n)
        n = nAvail;
    y = (float)shift + px[1];
    rect[0] = px[0];
    rect[2] = px[2];
    rect[1] = y;
    rect[3] = lineHf + y;
    ff |= 0x200000;
    ce = w->view;
    cl = w->viewLine;
    for (i = 0; i < n; i++) {
        const CHATENT *e = &w->ent[ce];
        CHATMSG *m = &s_store[e->msg];
        char *text = m->text + e->lineStart[cl], c;
        unsigned av = i == 0 ? (unsigned)(int)((double)alpha * f) : alpha;
        float r[4];
        int k = m->split - e->lineStart[cl];
        if (k < 0)
            k = 0;
        else if (e->lineLen[cl] < k)
            k = e->lineLen[cl];
        r[0] = rect[0], r[1] = rect[1], r[2] = rect[2], r[3] = rect[3];
        c = text[k];
        text[k] = 0;
        fontDrawTextF(w->font, text, r, ff, (m->color1 & 0xffffff) | av << 24);
        r[0] = (float)fontTextWidth(w->font, text, w->fontFlags) + r[0];
        text[k] = c;
        c = text[e->lineLen[cl]];
        text[e->lineLen[cl]] = 0;
        fontDrawTextF(w->font, text + k, r, ff, (m->color2 & 0xffffff) | av << 24);
        text[e->lineLen[cl]] = c;
        ff &= ~0x200000u;
        if (i < n - 1) {
            cl++;
            if (e->nLines <= cl) {
                cl = 0;
                ce++;
                if (ce == w->cap)
                    ce = 0;
            }
        }
        rect[1] = rect[3];
        rect[3] = lineHf + rect[3];
    }
    return 1;
}

static float clampf(float v, float lo, float hi)
{
    if (v < lo)
        return lo;
    return hi < v ? hi : v;
}

/* @ 0x4ae2e0  the widget's draw (0x16 for an unframed one, 0x265 - the dialog's draw - for a framed one): a framed
 * widget first gets the message box's panel (0x4acc30 kind 0: `messagebox` with its middle, white with the widget's
 * alpha, mode 4) on its rectangle grown by 25 x 10 pixels (0x4af120); then mode 0x200 is 0x4ae710 (chatDraw); the
 * modes 0 / 0x100 draw from the view position a line per row of the font's height, each row clipped to the
 * rectangle; when fewer lines are left than fit they start lower by the missing rows (flags 0xff0000 = 0) or at the
 * top (0x10000); each line in two pieces, up to the message's split with colour 1, the rest with colour 2, both with
 * the widget's alpha (no fading). Modern: the panel's pixels follow UiScale, as the frame's corners (gmrPanelFrame). */
static int chatDrawBox(GMPADDR *a, CHAT *w)
{
    unsigned alpha = gmpGetColor(a) & 0xff000000u;
    float rect[4], clip[4], row[4], x0, top;
    int lineH, nVis, nAvail, n, ce, cl, i;
    if (w->framed) {
        gmpGetRect(a, rect);
        rect[0] -= 25.0f * g_modern.uiScale / (float)g_screenW;
        rect[2] += 25.0f * g_modern.uiScale / (float)g_screenW;
        rect[1] -= 10.0f * g_modern.uiScale / (float)g_screenH;
        rect[3] += 10.0f * g_modern.uiScale / (float)g_screenH;
        gmrPanelFrame(rect, 0, alpha | 0xffffffu, 4);
    }
    if (!w->count)
        return 1;
    if (!entIn(w, w->view))
        return 0;
    if ((w->flags & 0xff00) == 0x200)
        return chatDraw(a, w);
    if ((w->flags & 0xff00) != 0 && (w->flags & 0xff00) != 0x100)
        return 0;
    lineH = fontLineHeight(w->font);
    gmpGetRect(a, rect);
    r2dToScreen(rect, clip);
    memcpy(row, clip, sizeof(row));
    nVis = chatVisible(a, w);
    nAvail = chatLinesFrom(w, w->view, w->viewLine);
    if (nVis < nAvail)
        n = nVis;
    else {
        n = nAvail;
        if (nAvail < nVis) {
            if (!(w->flags & 0xff0000))
                row[1] += (float)((nVis - nAvail) * lineH);
            else if ((w->flags & 0xff0000) != 0x10000)
                return 0;
        }
    }
    top = row[1];
    row[1] = clampf(top, clip[1], clip[3]);
    row[3] = clampf(top + (float)lineH, clip[1], clip[3]);
    x0 = row[0];
    ce = w->view;
    cl = w->viewLine;
    for (i = 0; i < n; i++) {
        const CHATENT *e = &w->ent[ce];
        CHATMSG *m = &s_store[e->msg];
        char *text = m->text + e->lineStart[cl], c;
        int k = m->split - e->lineStart[cl];
        float bottom;
        if (k < 0)
            k = 0;
        else if (e->lineLen[cl] < k)
            k = e->lineLen[cl];
        c = text[k];
        text[k] = 0;
        fontDrawTextF(w->font, text, row, w->fontFlags, (m->color1 & 0xffffffu) | alpha);
        row[0] += (float)fontTextWidth(w->font, text, w->fontFlags);
        text[k] = c;
        c = text[e->lineLen[cl]];
        text[e->lineLen[cl]] = 0;
        fontDrawTextF(w->font, text + k, row, w->fontFlags, (m->color2 & 0xffffffu) | alpha);
        text[e->lineLen[cl]] = c;
        if (i < n - 1) {
            cl++;
            if (e->nLines <= cl) {
                cl = 0;
                ce++;
                if (ce == w->cap)
                    ce = 0;
            }
        }
        bottom = row[3];
        row[1] = clampf(bottom, clip[1], clip[3]);
        row[3] = clampf(bottom + (float)lineH, clip[1], clip[3]);
        row[0] = x0;
    }
    return 1;
}

/* @ 0x4ad950  the widget set up: priority, font and its flags, the number of messages and lines, the mode, (the
 * life time: tested, the constant 5 s is used), framed; the store's messages are offered at once */
static int chatSetup(GMPADDR *a, int prior, FONT *font, unsigned fontFlags, int messages, int lines, unsigned flags,
                     float life, int framed)
{
    CHAT *w;
    int i;
    if (!a || !font || !(life > 1e-06f) || messages < 0 || messages >= CHAT_MSGS || lines <= 0 || a->id != GMR_CHA ||
        (w = (CHAT *)a->user) == NULL)
        return 0;
    w->ent = (CHATENT *)memCalloc((size_t)messages + 1, sizeof(CHATENT));
    if (!w->ent)
        return 0;
    w->flags = flags;
    w->cap = messages + 1;
    w->lines = lines;
    w->font = font;
    w->fontFlags = fontFlags;
    w->framed = framed;
    w->prior = prior;
    for (i = s_start; s_count > 0 && msgIn(i); i = (i + 1) % CHAT_MSGS)
        chatTake(a, w, i);
    for (i = 0; i < 8; i++)             /* (modern: the live widgets, chatPullNow) */
        if (!s_live[i] || s_live[i] == a) {
            s_live[i] = a;
            break;
        }
    return 1;
}

/* (modern) a stored line goes into every live widget at once (the widget's GMP_TIMER pull 0x4ad474 also runs) */
static int chatPullNow(void)
{
    int i;
    for (i = 0; i < 8; i++)
        if (s_live[i] && s_live[i]->magic == GMP_MAGIC && s_live[i]->id == GMR_CHA && s_live[i]->user)
            chatPull(s_live[i], (CHAT *)s_live[i]->user);
    return 1;
}

/* the lobby's chat box (menunet.c): 0x4ad950 on a widget made by a screen */
int chatSetupWidget(GMPADDR *a, int prior, FONT *font, unsigned fontFlags, int messages, int lines, unsigned flags,
                    float life, int framed)
{
    return chatSetup(a, prior, font, fontFlags, messages, lines, flags, life, framed);
}

/* @ 0x4adb10  the widget's priority (the Options "Cockpit options" page) */
int chatSetPrior(GMPADDR *a, int prior)
{
    CHAT *w;
    if (!a || a->id != GMR_CHA || (w = (CHAT *)a->user) == NULL)
        return 0;
    w->prior = prior;
    return 1;
}

/* @ 0x4ad370 0x6b / 0x27e  the map's start and the race reset: every message is aged by 10 s, the widget's
 * entries lose their time and the store is emptied (0x4addf0; not in the network modes) */
static void chatReset(CHAT *w)
{
    int i, e;
    for (i = s_start; s_store && s_count > 0 && msgIn(i); i = (i + 1) % CHAT_MSGS)
        s_store[i].age = s_store[i].age + 10.0f;
    if (w && w->ent)
        for (e = w->first; entIn(w, e);) {
            w->ent[e].time = 0.0f;
            e++;
            if (e == w->cap)
                e = 0;
        }
    s_count = 0;
}

/* @ 0x4ad370  '&CHA' */
static int chatProc(int msg, GMPADDR *from, void *param, void *user, GMPADDR *self)
{
    static const float s_full[4] = {0.0f, 0.0f, 1.0f, 1.0f};      /* 0x564830 */
    CHAT *w = (CHAT *)user;
    int res = 0, i;
    if (gmpIsSystemMessage(msg, from, param, user, self, &res))
        return res;
    switch (msg) {
    case GMP_CREATE:
        w = (CHAT *)memCalloc(1, sizeof(CHAT));
        if (!w) {
            logLevel(0, "CHAT CONSOLE: No memory\n");
            return 0;
        }
        gmpSetUserData(self, w);
        gmpSetRect(self, s_full);
        gmpSetColor(self, 0xffffffffu);
        w->bg = 0x7f000020u;
        return 1;
    case GMP_DESTROY:
        for (i = 0; i < 8; i++)
            if (s_live[i] == self)
                s_live[i] = NULL;
        if (w) {
            memFree(w->ent);
            memFree(w);
        }
        gmpSetUserData(self, NULL);
        return 1;
    case GMP_TIMER:                 /* 0x4ad474: not while the gmp is idle (the original: for a widget of the
                                     * race screen's group 0x148fe18 only) */
        if (!w || gmpIsGMPIdle())
            return 1;
        chatPull(self, w);
        if ((w->flags & 0xff00) == 0x100 || (w->flags & 0xff00) == 0x200)
            chatTick(w, g_gmp.dt);
        return 1;
    case GMP_RENDER_ITEM:           /* 0x4ad4d0: an unframed widget; 0x265 (0x4ad78b): a framed one (the dialog's
                                     * draw) - a widget of the race screen only while the race screen is the top one
                                     * (so the race's lines go under the pause menu and the results page) */
    case 0x265:
        if (w && w->ent && (msg == 0x265) == (w->framed != 0)) {
            GMPGROUP *grp = gmpGetGroup(self);
            if (grp && grp == gmRaceScreen() && grp != gmpGetTopScreen() && !gmrMessageBoxTopIs(0xa47e))
                return 1;           /* (modern, 2026-12-10: but over the network start's sync box, whose
                                     * "Waiting for players..." line is a chat line, race.c) */
            if ((w->flags & 0xff00) == 0x200) {
                if (!luaFxHudHidden()) {    /* (modern Lua rc.hud(false): not drawn) */
                    hudScaleBegin(0.0f, 0.5f);  /* modern, HudScale: the race's chat lines about the left edge */
                    chatDrawBox(self, w);
                    hudScaleEnd();
                }
            } else
                chatDrawBox(self, w);
        }
        return 1;
    case GMP_TIMER_CLASS:           /* 0x4ad5bb: every message's age (also while the gmp is idle; modern PauseFreeze:
                                     * not then) */
        for (i = s_start; s_store && s_count > 0 && msgIn(i); i = (i + 1) % CHAT_MSGS)
            s_store[i].age = modernGameDt() + s_store[i].age;
        return 1;
    case GMP_INIT_MAP:
    case 0x27e:
        chatReset(w);
        return 1;
    case 0x267:                     /* the screen fades in / out: the widget's alpha over 0.5 s */
    case 0x26f:
        gmpAnimColor(self, 3, 0, 0xff, 0.5f, 0, 1);
        return 1;
    case 0x268:
    case 0x270:
        gmpAnimColor(self, 3, 0xff, 0, 0.5f, 0, 1);
        return 1;
    case 4:
    case 9:
    case 12:
        return 1;
    }
    return msg >= GMP_INIT_APP && msg <= GMP_TERM ? 1 : 0;
}

/* the '&CHA' 0x2719 part of 0x4a5f60: the race's chat widget */
int chatCreate(void)
{
    static const float rect[4] = {0.025f, 0.43333334f, 0.525f, 0.71666670f};
    int prior = 1;
    if (!s_classDone) {             /* 0x4a3600: the class; its message 0x69: the store */
        if (!gmpRegisterClass(GMR_CHA, "GMR_Chat", chatProc, 99))
            return 0;
        s_classDone = 1;
    }
    if (!s_store) {
        s_store = (CHATMSG *)memCalloc(CHAT_MSGS, sizeof(CHATMSG));
        if (!s_store) {
            logLevel(0, "CHAT CONSOLE: not enugh memory for %d messages\n", 100);
            return 0;
        }
    }
    g_chatRace = gmpCreateAddress(GMR_CHA, 0x2719, 2, NULL, NULL, -1);
    if (!g_chatRace)
        return 0;
    gmpSetRect(g_chatRace, rect);               /* 0x4debe0 (dlgMAIN chatRace), then 0x4ada70 with these values */
    if (!cfgGetInt("Player", "AutoChatPrior", &prior))
        prior = 1;                              /* (the default registered by 0x4e27d0) */
    return chatSetup(g_chatRace, prior, g_fontSmash20, 0x100001, 5, 5, 0x10200, 5.0f, 0);
}

void chatDestroy(void)
{
    if (gmpFindAddress(GMR_CHA, 0x2719))
        gmpDestroyAddress(GMR_CHA, 0x2719);
    g_chatRace = NULL;
    s_start = 0;                                /* (0x4addf0 empties the store; rebuild: also at the widget's end) */
    s_count = 0;
}
