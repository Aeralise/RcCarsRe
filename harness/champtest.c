/* The profile's records after a race / a lap against the original (src\game\champmath.c): 0x4c57c0 and 0x4c5660 run
 * in the mapped copy with their queries redirected (the player 0x4e8600, the car 0x4870c0, its racer record 0x4ea310,
 * the track / laps / car / mode 0x4a4d70 / 0x4a4cd0 / 0x4a4d50 / 0x4a4db0, the chat gate 0x4a4dc0 = 0, the odometer
 * 0x50ba80, the prizes 0x4a9090, the save 0x4e7fe0 = 1, GetLocalTime through its import slot 0x554070) on random
 * profiles; the rebuild's champRaceRecord / champLapRecord get the same inputs. The whole profile (0x27f8 bytes), the
 * prize (the cash) and the champion flag 0x14a43c8 must agree. */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "peload.h"
#include "players.h"
#include "champ.h"

static unsigned s_seed = 4242;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return s_seed >> 8;
}
static float rndf(float lo, float hi)
{
    return lo + (hi - lo) * (float)(rnd() % 1000000u) / 1000000.0f;
}

static PLAYER *s_p;
static int s_car[0x40];                 /* a stand-in car object (only its address is used) */
static unsigned char s_rec[0x64];       /* the racer record 0x4ea310 copies */
static int s_track, s_laps, s_carIdx, s_mode, s_prizes[3];
static float s_odo;
static SYSTEMTIME s_st;

static void *__cdecl hPlayer(void) { return s_p; }
static void *__cdecl hCar(int i) { (void)i; return s_car; }
static int __cdecl hRecord(void *car, void *out)
{
    (void)car;
    memcpy(out, s_rec, sizeof(s_rec));
    return 1;
}
static int __cdecl hTrack(void) { return s_track; }
static int __cdecl hLaps(void) { return s_laps; }
static int __cdecl hCarIdx(void) { return s_carIdx; }
static int __cdecl hMode(void) { return s_mode; }
static int __cdecl hGate(void *car, int a, int b) { (void)car, (void)a, (void)b; return 0; }
static float __cdecl hOdo(void *car) { (void)car; return s_odo; }
static int __cdecl hCosts(int track, int *access, int *tariff, int *prizes)
{
    (void)track, (void)access, (void)tariff;
    if (prizes)
        memcpy(prizes, s_prizes, sizeof(s_prizes));
    return 1;
}
static int __cdecl hSave(const char *path, void *p) { (void)path, (void)p; return 1; }
static void WINAPI hTime(SYSTEMTIME *st) { *st = s_st; }

static void jmpTo(void *at, void *to, unsigned char *saved)
{
    DWORD old;
    unsigned char code[5];
    int rel = (int)((unsigned char *)to - ((unsigned char *)at + 5));
    code[0] = 0xe9;
    memcpy(code + 1, &rel, 4);
    VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(saved, at, 5);
    memcpy(at, code, 5);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
}

static void restore(void *at, const unsigned char *saved)
{
    DWORD old;
    VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old);
    memcpy(at, saved, 5);
    FlushInstructionCache(GetCurrentProcess(), at, 5);
}

static int report(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
}

static void randomRecord(RACEREC *r)
{
    unsigned k = rnd() % 5;
    r->time = k == 0 ? 1e6f : k == 1 ? 2e6f : k == 2 ? (float)(int)(rnd() % 3000u) : rndf(5.0f, 400.0f);
    r->value1 = (int)(rnd() % 3);
    r->unk08 = (int)rnd();
    r->value3 = (int)rnd();
    r->value4 = (int)rnd();
    r->value5 = (int)rnd();
    r->unk18 = (int)rnd();
    r->a[0] = (unsigned short)rnd(), r->a[1] = (unsigned short)rnd(), r->a[2] = (unsigned short)rnd();
    r->a[3] = (unsigned short)rnd();
    r->b[0] = (unsigned short)rnd(), r->b[1] = (unsigned short)rnd(), r->b[2] = (unsigned short)rnd();
    r->b[3] = (unsigned short)rnd();
}

static void randomPlayer(PLAYER *p)
{
    int i, j;
    unsigned char *b = (unsigned char *)p;
    for (i = 0; i < (int)sizeof(PLAYER); i++)
        b[i] = (unsigned char)rnd();
    p->face = NULL;
    p->time = rndf(0.0f, 100000.0f);
    p->points = (int)(rnd() % 100000u) - 1000;
    p->score = (int)(rnd() % 100000u);
    p->value124 = rndf(0.0f, 1e6f);
    for (i = 0; i < 3; i++) {
        p->cars[i].owned = (int)(rnd() % 2);
        for (j = 0; j < 4; j++)
            p->cars[i].value[j] = (int)(rnd() % 5) - 1;
    }
    for (i = 0; i < 10; i++) {
        PLAYERTRACK *t = &p->tracks[i];
        randomRecord(&t->best);
        randomRecord(&t->bestLap);
        if (rnd() % 3 == 0)
            t->bestLap.time = (float)(int)(rnd() % 4000u);
        for (j = 0; j < 20; j++)
            randomRecord(&t->races[j]);
        t->total = rndf(0.0f, 50000.0f);
        t->races_ = (int)(rnd() % 100u);
        t->place = rnd() % 4 == 0 ? 0x7fffffff : (int)(rnd() % 8) - 1;
        t->value = rndf(0.0f, 1e5f);
    }
}

int test_champ(int iters)
{
    static const struct {
        unsigned addr;
        void *fn;
    } hooks[11] = {{0x4e8600, (void *)hPlayer}, {0x4870c0, (void *)hCar}, {0x4ea310, (void *)hRecord},
                   {0x4a4d70, (void *)hTrack}, {0x4a4cd0, (void *)hLaps}, {0x4a4d50, (void *)hCarIdx},
                   {0x4a4db0, (void *)hMode}, {0x4a4dc0, (void *)hGate}, {0x50ba80, (void *)hOdo},
                   {0x4a9090, (void *)hCosts}, {0x4e7fe0, (void *)hSave}};
    static const int modes[8] = {1, 2, 3, 4, 5, 5, 5, 7};
    unsigned char saved[11][5];
    void **slot = (void **)(uintptr_t)0x554070, *oldSlot;
    unsigned *flags = (unsigned *)(uintptr_t)0x149a710, oldFlags;
    int *bonus = (int *)(uintptr_t)0x14a48e4, *champion = (int *)(uintptr_t)0x14a43c8;
    PLAYER *a = (PLAYER *)malloc(sizeof(PLAYER)), *b = (PLAYER *)malloc(sizeof(PLAYER));
    long calls[2] = {0}, bad[2] = {0};
    DWORD old;
    int it, i, fails = 0;
    if (sizeof(PLAYER) != 0x27f8 || sizeof(RACEREC) != 0x2c || !a || !b) {
        printf("champ: PLAYER 0x%x / RACEREC 0x%x bytes\n", (unsigned)sizeof(PLAYER), (unsigned)sizeof(RACEREC));
        return 1;
    }
    for (i = 0; i < 11; i++)
        jmpTo((void *)(uintptr_t)hooks[i].addr, hooks[i].fn, saved[i]);
    VirtualProtect(slot, 4, PAGE_READWRITE, &old);
    oldSlot = *slot;
    *slot = (void *)hTime;
    oldFlags = *flags;
    *flags = 0;
    for (it = 0; it < iters * 2 + 50; it++) {
        int prize = 0, res, orig, place;
        float raceTime, playTime, bestLap;
        randomPlayer(a);
        s_track = (int)(rnd() % 10);
        s_laps = (int)(rnd() % 20);
        s_carIdx = (int)(rnd() % 3);
        s_mode = modes[rnd() % 8];
        for (i = 0; i < 3; i++)
            s_prizes[i] = (int)(rnd() % 3000u);
        s_odo = rndf(0.0f, 5000.0f);
        s_st.wYear = (WORD)(2000 + rnd() % 30), s_st.wMonth = (WORD)(1 + rnd() % 12);
        s_st.wDayOfWeek = (WORD)(rnd() % 7), s_st.wDay = (WORD)(1 + rnd() % 28);
        s_st.wHour = (WORD)(rnd() % 24), s_st.wMinute = (WORD)(rnd() % 60), s_st.wSecond = (WORD)(rnd() % 60);
        s_st.wMilliseconds = (WORD)(rnd() % 1000);
        for (i = 0; i < (int)sizeof(s_rec); i++)
            s_rec[i] = (unsigned char)rnd();
        raceTime = rnd() % 4 == 0 ? a->tracks[s_track].races[s_laps].time : rndf(5.0f, 600.0f);
        playTime = rndf(0.0f, 900.0f);
        bestLap = rnd() % 4 == 0 ? a->tracks[s_track].best.time : rndf(5.0f, 200.0f);
        place = (int)(rnd() % 8) - 1;
        memcpy(s_rec + 0x14, &raceTime, 4);
        memcpy(s_rec + 0x18, &playTime, 4);
        memcpy(s_rec + 0x24, &place, 4);
        memcpy(s_rec + 0x2c, &bestLap, 4);
        *bonus = (int)(rnd() % 500u);
        memcpy(b, a, sizeof(PLAYER));
        /* after the race */
        s_p = a;
        *champion = 0;
        ORIG_FN(void(__cdecl *)(void), 0x4c57c0)();
        orig = *champion;
        res = champRaceRecord(b, s_track, s_laps, s_mode, s_carIdx, raceTime, place, s_odo, *bonus, s_prizes, &s_st,
                              &prize);
        calls[0]++;
        if (memcmp(a, b, sizeof(PLAYER)) || orig != ((res & 2) != 0)) {
            if (bad[0] < 3) {
                const unsigned char *x = (const unsigned char *)a, *y = (const unsigned char *)b;
                int off = 0;
                while (off < (int)sizeof(PLAYER) && x[off] == y[off])
                    off++;
                printf("  race: track %d laps %d mode %d place %d: champion %d / %d, cash %d / %d, first difference "
                       "at +0x%x\n", s_track, s_laps, s_mode, place, orig, (res & 2) != 0, a->points, b->points, off);
            }
            bad[0]++;
            memcpy(b, a, sizeof(PLAYER));
        }
        /* a lap closed (the modes 0x4c5660 records in) */
        if (s_mode != 1 && s_mode != 4 && s_mode != 5 && s_mode != 2 && s_mode != 3 && s_mode != 7)
            continue;
        s_p = a;
        ORIG_FN(int(__cdecl *)(void), 0x4c5660)();
        champLapRecord(b, s_track, s_carIdx, bestLap, &s_st);
        calls[1]++;
        if (memcmp(a, b, sizeof(PLAYER))) {
            if (bad[1] < 3)
                printf("  lap: track %d car %d best %g: %g / %g\n", s_track, s_carIdx, bestLap,
                       a->tracks[s_track].best.time, b->tracks[s_track].best.time);
            bad[1]++;
        }
    }
    *flags = oldFlags;
    *slot = oldSlot;
    for (i = 0; i < 11; i++)
        restore((void *)(uintptr_t)hooks[i].addr, saved[i]);
    free(a);
    free(b);
    fails += report("champRace 0x4c57c0", calls[0], bad[0]);
    fails += report("champLap 0x4c5660", calls[1], bad[1]);
    return fails;
}

/* ---- the results page's championship bonus: 0x4c48e0 (the table feed) in the mapped copy with every call it makes
 * redirected (the widgets are stand-ins, the fonts' widths / heights random), against champBonus / champBonusRects:
 * the bonus 0x14a48e4, the bonus table's cells (hits, their points, the gap, its points), the race score's text
 * (0x14a45cc), the three statics' rectangles and the bonus table's visible flag must agree ---- */

static unsigned char s_bt2[0x10];       /* the bonus table 0x170f (only its magic and flags are read) */
static int s_bStt[5];                   /* the statics 0x1714, 0x1711, 0x1712, 0x1713, 0x1710 */
static int s_bTbl1[4];                  /* the results table 0x170e */
static unsigned char s_bCar[6][0x100], s_bData[0x5d40], s_bCtrl[0x40];
static unsigned char s_bTab[6][0x64];
static void *s_bPlayer;
static int s_bN, s_bPrizes[3], s_bFontW[4], s_bFontH[4], s_bCell[2][6], s_bCellSet[2][6];
static float s_bHits, s_bRectIn[3][4], s_bRectOut[3][4];
static int s_bRectSet[3];

static void *__cdecl bPlayerCar(int i) { (void)i; return s_bPlayer; }
static int __cdecl bRows(void *t) { (void)t; return s_bN; }
static int __cdecl bOne(void) { return 1; }
static void *__cdecl bNull(void) { return NULL; }
static int __cdecl bCell(void *t, int row, int col, void *font, unsigned ff, unsigned color, unsigned flags,
                         const char *fmt, ...)
{
    va_list ap;
    (void)font, (void)ff, (void)color, (void)flags, (void)fmt;
    if (t == (void *)s_bt2 && row >= 0 && row < 2 && col >= 0 && col < 6) {
        va_start(ap, fmt);
        s_bCell[row][col] = va_arg(ap, int);
        va_end(ap);
        s_bCellSet[row][col] = 1;
    }
    return 1;
}
static void __cdecl bTime(float t, char *buf, int n) { (void)t, (void)n; buf[0] = 0; }
static float __cdecl bZero(void *car) { (void)car; return 0.0f; }
static const char *__stdcall bConv(unsigned id) { (void)id; return "x %i"; }
static const char *__stdcall bString(void *tbl, unsigned id) { (void)tbl, (void)id; return "y %i"; }
static int __cdecl bMode(void) { return 5; }
static int __cdecl bTrack(void) { return 0; }
static int __cdecl bCosts(int track, int *access, int *tariff, int *prizes)
{
    (void)track, (void)access, (void)tariff;
    if (prizes)
        memcpy(prizes, s_bPrizes, sizeof(s_bPrizes));
    return 1;
}
static int __cdecl bMoney(float v, char *buf, int n) { (void)v, (void)n; buf[0] = 0; return 1; }
static float __cdecl bHits(void *car) { (void)car; return s_bHits; }
static int __cdecl bStt(void *a, const char *fmt, ...) { (void)a, (void)fmt; return 1; }
static int __cdecl bSprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsprintf(buf, fmt, ap);
    va_end(ap);
    return r;
}
static int __cdecl bCfg(int a, const char *s, const char *k, int *out) { (void)a, (void)s, (void)k; *out = 0; return 1; }
static int __cdecl bWidth(void *font, const char *s, unsigned f)
{
    (void)s, (void)f;
    return s_bFontW[(uintptr_t)font & 3];
}
static int __cdecl bHeight(void *font) { return s_bFontH[(uintptr_t)font & 3]; }
static int bStatic(void *a)
{
    int i;
    for (i = 0; i < 3; i++)
        if (a == (void *)&s_bStt[1 + i])
            return i;
    return -1;
}
static int __cdecl bGetRect(void *a, float *r)
{
    int i = bStatic(a);
    if (i >= 0)
        memcpy(r, s_bRectIn[i], 16);
    return 1;
}
static int __cdecl bSetRect(void *a, const float *r)
{
    int i = bStatic(a);
    if (i >= 0) {
        memcpy(s_bRectOut[i], r, 16);
        s_bRectSet[i] = 1;
    }
    return 1;
}

int test_champbonus(int iters)
{
    static const struct {
        unsigned addr;
        void *fn;
    } hooks[23] = {{0x4870c0, (void *)bPlayerCar}, {0x4bcb00, (void *)bRows}, {0x4bc5a0, (void *)bOne},
                   {0x4e5cf0, (void *)bNull}, {0x4bc9e0, (void *)bOne}, {0x4bc6d0, (void *)bCell},
                   {0x49eca0, (void *)bTime}, {0x50bab0, (void *)bZero}, {0x401800, (void *)bConv},
                   {0x4bc9a0, (void *)bOne}, {0x4a4db0, (void *)bMode}, {0x4a4d70, (void *)bTrack},
                   {0x4a9090, (void *)bCosts}, {0x4a9a00, (void *)bMoney}, {0x4f38d0, (void *)bHits},
                   {0x4015f0, (void *)bString}, {0x4bb8c0, (void *)bStt}, {0x5461bb, (void *)bSprintf},
                   {0x404770, (void *)bCfg}, {0x46fe80, (void *)bWidth}, {0x46fd60, (void *)bHeight},
                   {0x43eb60, (void *)bGetRect}, {0x43eb10, (void *)bSetRect}};
    static const unsigned globals[11] = {0x14a47d0, 0x14a47d4, 0x14a47cc, 0x14a47d8, 0x14a47dc, 0x14a47e0, 0x14a43b0,
                                         0x149a690, 0x149a694, 0x149a698, 0x14a48e4};
    unsigned char saved[23][5];
    uintptr_t old[11];
    uintptr_t *g[11];
    int *bonus = (int *)(uintptr_t)0x14a48e4;
    const char *scoreText = (const char *)(uintptr_t)0x14a45cc;
    long calls = 0, bad = 0, inBranch = 0;
    int it, i, j;
    for (i = 0; i < 11; i++) {
        g[i] = (uintptr_t *)(uintptr_t)globals[i];
        old[i] = *g[i];
    }
    *g[0] = (uintptr_t)s_bTbl1;
    *g[1] = (uintptr_t)&s_bStt[0];
    *g[2] = (uintptr_t)s_bt2;
    *g[3] = (uintptr_t)&s_bStt[1];
    *g[4] = (uintptr_t)&s_bStt[2];
    *g[5] = (uintptr_t)&s_bStt[3];
    *g[6] = (uintptr_t)&s_bStt[4];
    *g[7] = 0x10 | 1, *g[8] = 0x10 | 2, *g[9] = 0x10 | 3;     /* fake fonts: cockpit 1, Smash20 2, Smash26 3 */
    {
        unsigned magic = 0x474d5053;
        void *p = s_bData, *c = s_bCtrl;
        memcpy(s_bt2, &magic, 4);
        memcpy(s_bData + 0x5d3c, &c, 4);
        for (i = 0; i < 6; i++) {
            memcpy(s_bCar[i] + 0xe8, &p, 4);
            strcpy((char *)s_bCar[i] + 0x14, "car");
        }
    }
    for (i = 0; i < 23; i++)
        jmpTo((void *)(uintptr_t)hooks[i].addr, hooks[i].fn, saved[i]);
    for (it = 0; it < iters * 2 + 50; it++) {
        int me, branch, sentinel = (int)0x80706050, expFlag;
        float t = rndf(20.0f, 200.0f);
        unsigned flagsBefore;
        CHAMPBONUS e;
        s_bN = 1 + (int)(rnd() % 6);
        me = rnd() % 10 == 0 ? -1 : (int)(rnd() % (unsigned)s_bN);
        for (i = 0; i < s_bN; i++) {
            void *car = s_bCar[i];
            float best = rndf(5.0f, 100.0f);
            unsigned k = rnd() % 8;
            memset(s_bTab[i], 0, 0x64);
            memcpy(s_bTab[i], &car, 4);
            memcpy(s_bTab[i] + 0x14, &t, 4);
            memcpy(s_bTab[i] + 0x2c, &best, 4);
            t = k == 0 ? t : k == 1 ? t + (float)(int)(rnd() % 30u) + 0.5f : k == 2 ? 1e6f : t + rndf(0.0f, 40.0f);
        }
        s_bPlayer = me >= 0 ? (void *)s_bCar[me] : (void *)&s_bStt[4];
        s_bHits = (float)(int)(rnd() % 40u);
        for (i = 0; i < 3; i++)
            s_bPrizes[i] = (int)(rnd() % 1500u);
        for (i = 1; i < 4; i++) {
            s_bFontW[i] = (int)(rnd() % 400u) - (rnd() % 20 == 0 ? 50 : 0);
            s_bFontH[i] = 5 + (int)(rnd() % 60u);
        }
        for (i = 0; i < 3; i++) {
            s_bRectIn[i][0] = rndf(0.0f, 1.0f), s_bRectIn[i][1] = rndf(0.5f, 0.9f);
            s_bRectIn[i][2] = rndf(0.0f, 1.0f), s_bRectIn[i][3] = s_bRectIn[i][1] + rndf(0.0f, 0.2f);
            s_bRectSet[i] = 0;
        }
        memset(s_bCellSet, 0, sizeof(s_bCellSet));
        flagsBefore = rnd() & ~4u;
        memcpy(s_bt2 + 0xc, &flagsBefore, 4);
        *bonus = sentinel;
        ORIG_FN(void(__cdecl *)(int, void *), 0x4c48e0)(s_bN, s_bTab);
        calls++;
        branch = me >= 0 && me < 3 && me < s_bN - 1;
        expFlag = branch ? 4 : 0;
        if (branch) {
            float mine, next;
            int w[3], h[3];
            float r[3][4];
            inBranch++;
            memcpy(&mine, s_bTab[me] + 0x14, 4);
            memcpy(&next, s_bTab[me + 1] + 0x14, 4);
            champBonus(mine, next, s_bHits, s_bPrizes[me], s_bPrizes[2], &e);
            w[0] = s_bFontW[3], w[1] = s_bFontW[1], w[2] = s_bFontW[2];
            h[0] = s_bFontH[3], h[1] = s_bFontH[1], h[2] = s_bFontH[2];
            memcpy(r, s_bRectIn, sizeof(r));
            champBonusRects(w, h, r);
            if (*bonus != e.bonus || !s_bCellSet[0][0] || s_bCell[0][0] != e.hits || s_bCell[0][1] != e.hitPts ||
                s_bCell[0][3] != e.gap || s_bCell[0][4] != e.gapPts || atoi(scoreText) != e.score ||
                ((*(unsigned *)(s_bt2 + 0xc)) & 4) != (unsigned)expFlag) {
                if (bad < 3)
                    printf("  bonus: me %d n %d: bonus %d / %d, gap %d / %d, hits %d / %d, score %s / %d\n", me, s_bN,
                           *bonus, e.bonus, s_bCell[0][3], e.gap, s_bCell[0][0], e.hits, scoreText, e.score);
                bad++;
                continue;
            }
            for (i = 0; i < 3; i++)
                for (j = 0; j < 4; j++)
                    if (!s_bRectSet[i] || memcmp(&s_bRectOut[i][j], &r[i][j], 4)) {
                        if (bad < 3)
                            printf("  rect %d.%d: %.9g / %.9g\n", i, j, s_bRectOut[i][j], r[i][j]);
                        bad++;
                        i = 3;
                        break;
                    }
        } else if (*bonus != sentinel || ((*(unsigned *)(s_bt2 + 0xc)) & 4) != 0) {
            if (bad < 3)
                printf("  no bonus: me %d n %d: bonus %d\n", me, s_bN, *bonus);
            bad++;
        }
    }
    for (i = 0; i < 23; i++)
        restore((void *)(uintptr_t)hooks[i].addr, saved[i]);
    for (i = 0; i < 11; i++)
        *g[i] = old[i];
    printf("  (%ld of the calls in the bonus branch)\n", inBranch);
    return report("champBonus 0x4c48e0", calls, bad);
}
