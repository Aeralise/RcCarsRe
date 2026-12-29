/* The garage's prices against the original (src\game\garageprice.c): made-up championship.ini prices (some
 * missing) behind the original's ini reader 0x43ca90 (redirected in the mapped copy) and the rebuild's iniGetInt;
 * car 0x49fce0 / 0x49fd30, booster 0x4a0220 / 0x4a02a0, resonator 0x4a0a80 / 0x4a0690 (prices of every car and
 * level, -1 .. 3 out of range too), and a player's car sold with its upgrades 0x4d64f0 (random levels -1 .. 5). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "peload.h"
#include "gm.h"
#include "players.h"
#include "garage.h"

typedef int (__cdecl *fn_price)(int, int *);
typedef int (__cdecl *fn_lprice)(int, int, int *);
typedef int (__cdecl *fn_value)(const void *, int);

static unsigned s_seed = 777;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return s_seed >> 8;
}

/* the made-up price table: section, key -> value (missing: no entry) */
#define NKEYS 40
static struct {
    char sect[0x20], key[0x20];
    int value;
} s_keys[NKEYS];
static int s_nKeys;
static int s_complete;              /* every key present (the purchase tests: the original's unset price differs) */

static void addKey(const char *sect, const char *key)
{
    if (!s_complete && rnd() % 10 == 0)     /* one in ten missing */
        return;
    strcpy(s_keys[s_nKeys].sect, sect);
    strcpy(s_keys[s_nKeys].key, key);
    s_keys[s_nKeys].value = (rnd() % 7 == 0) ? (int)(rnd() % 100000000u) - 50000000 : (int)(rnd() % 20000u);
    s_nKeys++;
}

static void makeTable(void)
{
    static const char *fmt[3] = {"Boost-Car%i", "Resonator-Car%i", "Tires-Car%i"};
    char sect[0x20], key[0x20];
    int car, f, l;
    s_nKeys = 0;
    for (car = 1; car <= 3; car++) {
        sprintf(sect, "Car%i", car);
        addKey(sect, "AccessCash");
        for (f = 0; f < 3; f++)
            for (l = 1; l <= 3; l++) {
                sprintf(sect, fmt[f], car);
                sprintf(key, "Level%i", l);
                addKey(sect, key);
            }
    }
}

static int lookup(const char *sect, const char *key, int *out)
{
    int i;
    for (i = 0; i < s_nKeys; i++)
        if (!strcmp(s_keys[i].sect, sect) && !strcmp(s_keys[i].key, key)) {
            *out = s_keys[i].value;
            return 1;
        }
    return 0;
}

/* the rebuild's side */
INIFILE *g_champIni;
int iniGetInt(INIFILE *f, const char *sect, const char *key, int *out)
{
    (void)f;
    return lookup(sect, key, out) ? 1 : -1;
}

/* the original's 0x43ca90(ini, section, key, &out) */
static int __cdecl hookIniInt(void *ini, const char *sect, const char *key, int *out)
{
    (void)ini;
    return lookup(sect, key, out) ? 1 : 0;
}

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

/* ---- the garage's decisions and purchases: the original's page functions with their UI calls redirected ---- */

static PLAYER *s_plr;               /* the profile 0x4e8600 gives the original */
static int s_car, s_idx;            /* gsGetCar 0x4a4d50 / the car enum's value 0x4b5eb0, an enum's index 0x4b5e50 */
static int s_fake[16][8];           /* gmpGroupFind 0x43f310's widgets: magic 'SPMG', flags at +0xc */
static int s_fakeId[16], s_nFake;
static unsigned s_ids[8];           /* the game strings asked from crsConvertPtr 0x401800 */
static int s_nIds, s_blinkCalls;
static int s_plrBefore;
static long s_changed[4];           /* answers / car purchases that moved the cash (the tests reach both ways) */
static float s_blink;

static PLAYER *__cdecl hPlr(void) { return s_plr; }
static int __cdecl hCar(void) { return s_car; }
static int __cdecl hIdx(void *a) { (void)a; return s_idx; }
static int __cdecl hValue(void *a, int i) { (void)a; (void)i; return s_car; }
static int __cdecl hOne(void) { return 1; }
static void __cdecl hNone(void) {}

static int *__cdecl hFind(void *g, unsigned cls, int id)
{
    int i;
    (void)g, (void)cls;
    for (i = 0; i < s_nFake; i++)
        if (s_fakeId[i] == id)
            return s_fake[i];
    if (s_nFake == 16)
        return NULL;
    memset(s_fake[s_nFake], 0, sizeof(s_fake[0]));
    s_fake[s_nFake][0] = 0x474d5053;
    s_fakeId[s_nFake] = id;
    return s_fake[s_nFake++];
}

static const char *__stdcall hConvert(unsigned id)     /* (0x401800 pops its argument itself) */
{
    if (s_nIds < 8)
        s_ids[s_nIds] = id;
    s_nIds++;
    return "x";
}

static int __cdecl hMoney(float v, char *buf, int n)
{
    (void)v;
    if (buf && n > 0)
        buf[0] = 0;
    return 1;
}

static int __cdecl hBlink(void *a, float v)
{
    (void)a;
    s_blink = v;
    s_blinkCalls++;
    return 1;
}

typedef struct HOOK {
    unsigned addr;
    void *fn;
} HOOK;

static void hookAll(const HOOK *h, int n, unsigned char (*saved)[5])
{
    int i;
    for (i = 0; i < n; i++)
        jmpTo((void *)(uintptr_t)h[i].addr, h[i].fn, saved[i]);
}

static void unhookAll(const HOOK *h, int n, unsigned char (*saved)[5])
{
    int i;
    for (i = n - 1; i >= 0; i--)
        restore((void *)(uintptr_t)h[i].addr, saved[i]);
}

static void randomProfile(PLAYER *p)
{
    int i, j;
    memset(p, 0, sizeof(*p));
    for (i = 0; i < 3; i++) {
        p->cars[i].owned = (int)(rnd() % 2);
        for (j = 0; j < 4; j++)
            p->cars[i].value[j] = (int)(rnd() % 7) - 1;
    }
    p->points = (rnd() % 8 == 0) ? (int)(rnd() % 2000u) - 1000 : (int)(rnd() % 20000u);
    p->score = (int)(rnd() % 10000u);
}

/* the upgrade pages' level (0x4d5050 booster, 0x4d6b60 engine, 0x4d7450 tires) against garageUpgradeView: the
 * Upgrade / Downgrade flags, the booster's blink, the game strings asked, in order */
static int testViews(int iters, long *calls, long *bad)
{
    static const unsigned fn[3] = {0x4d5050, 0x4d6b60, 0x4d7450};
    static const HOOK hooks[] = {{0x4e8600, (void *)hPlr}, {0x4a4d50, (void *)hCar}, {0x4b5e50, (void *)hIdx},
                                 {0x43f310, (void *)hFind}, {0x401800, (void *)hConvert}, {0x4a9a00, (void *)hMoney},
                                 {0x4bba70, (void *)hBlink}, {0x49fe70, (void *)hOne}, {0x4a02e0, (void *)hOne},
                                 {0x4a06d0, (void *)hOne}, {0x4bb8c0, (void *)hOne}, {0x4b9fa0, (void *)hOne}};
    enum { NH = sizeof(hooks) / sizeof(hooks[0]) };
    unsigned char saved[NH][5];
    PLAYER *p = (PLAYER *)calloc(1, sizeof(PLAYER));
    int it, part, have, idx, i;
    hookAll(hooks, NH, saved);
    for (it = 0; it < iters / 50 + 1; it++) {
        makeTable();
        for (part = 0; part < 3; part++)
            for (have = -2; have <= 5; have++)
                for (idx = 0; idx < 3; idx++) {
                    GARAGEUPVIEW v;
                    unsigned want[2];
                    int nWant = 0, buy, sell, ok;
                    randomProfile(p);
                    s_car = (int)(rnd() % 3);
                    p->cars[s_car].value[part] = have;
                    s_plr = p, s_idx = idx, s_nFake = 0, s_nIds = 0, s_blinkCalls = 0, s_blink = -1.0f;
                    hFind(NULL, 0, 0x9c4)[3] = (rnd() % 2) ? 0x2006 : 6;   /* the buttons' flags before */
                    hFind(NULL, 0, 0x9c5)[3] = (rnd() % 2) ? 0x2006 : 6;
                    ORIG_FN(void(__cdecl *)(void *, int), fn[part])((void *)0x1234, (int)(rnd() % 2));
                    buy = (hFind(NULL, 0, 0x9c4)[3] & 0x2000) != 0;
                    sell = (hFind(NULL, 0, 0x9c5)[3] & 0x2000) != 0;
                    garageUpgradeView(have, idx, &v);
                    switch (v.state) {
                    case GU_LOCKED: want[nWant++] = v.status; break;
                    case GU_NEXT: want[nWant++] = v.priceLine; break;
                    case GU_INSTALLED: want[nWant++] = v.status, want[nWant++] = v.status2; break;
                    default: want[nWant++] = v.status2;
                    }
                    ok = buy == v.buy && sell == v.sell && s_nIds == nWant;
                    for (i = 0; ok && i < nWant; i++)
                        ok = s_ids[i] == want[i];
                    if (part == 0)
                        ok = ok && s_blinkCalls == 1 && s_blink == v.blink;
                    else
                        ok = ok && s_blinkCalls == 0;
                    calls[part]++;
                    if (!ok) {
                        if (bad[part] < 3)
                            printf("  upView part %d have %d idx %d: buy %d/%d sell %d/%d ids %d/%d blink %g/%g\n", part,
                                   have, idx, buy, v.buy, sell, v.sell, s_nIds, nWant, s_blink, v.blink);
                        bad[part]++;
                    }
                }
    }
    unhookAll(hooks, NH, saved);
    free(p);
    return 0;
}

/* the upgrade pages' answers (0x266 of 0x4d44e0 / 0x4d65d0 / 0x4d6ec0, Upgrade 0x9c4 / Downgrade 0x9c5) against
 * garageUpgradeBuy / garageUpgradeSell: the whole profile after (the page refresh, the preview, the card and the save
 * 0x4e7fe0 redirected to nothing) */
static int testAnswers(int iters, long *calls, long *bad)
{
    static const unsigned fn[3] = {0x4d44e0, 0x4d65d0, 0x4d6ec0};
    static const HOOK hooks[] = {{0x4e8600, (void *)hPlr}, {0x4a4d50, (void *)hCar}, {0x4b5e50, (void *)hIdx},
                                 {0x43f310, (void *)hFind}, {0x4d5050, (void *)hNone}, {0x4d6b60, (void *)hNone},
                                 {0x4d7450, (void *)hNone}, {0x43f3a0, (void *)hOne}, {0x49ee90, (void *)hOne},
                                 {0x4a7260, (void *)hOne}, {0x4e7fe0, (void *)hOne}};
    enum { NH = sizeof(hooks) / sizeof(hooks[0]) };
    unsigned char saved[NH][5];
    PLAYER *a = (PLAYER *)calloc(1, sizeof(PLAYER)), *b = (PLAYER *)calloc(1, sizeof(PLAYER));
    int it, part, k, id;
    hookAll(hooks, NH, saved);
    s_complete = 1;
    for (it = 0; it < iters / 5 + 1; it++) {
        makeTable();
        for (part = 0; part < 3; part++)
            for (k = 0; k < 2; k++) {
                int car;
                randomProfile(a);
                car = k ? (int)(rnd() % 3) : (int)(rnd() % 5) - 1;     /* Upgrade: cars -1 .. 3 too */
                *b = *a;
                s_plrBefore = a->points;
                id = k ? 0x9c5 : 0x9c4;
                s_plr = a, s_car = car, s_idx = (int)(rnd() % 3), s_nFake = 0;
                ORIG_FN(int(__cdecl *)(int, void *, void *, void *, void *), fn[part])(0x266, NULL, &id, (void *)0x1234,
                                                                                    NULL);
                if (k)
                    garageUpgradeSell(b, car, part);
                else
                    garageUpgradeBuy(b, car, part, s_idx);
                calls[3 + k]++;
                if (a->points != s_plrBefore)
                    s_changed[k]++;
                if (memcmp(a, b, sizeof(PLAYER))) {
                    if (bad[3 + k] < 3)
                        printf("  upgrade %s part %d car %d level %d: cash %d / %d\n", k ? "sell" : "buy", part, car,
                               s_idx, a->points, b->points);
                    bad[3 + k]++;
                }
            }
    }
    s_complete = 0;
    unhookAll(hooks, NH, saved);
    free(a);
    free(b);
    return 0;
}

/* Buy car 0x4d6190 / Sell car 0x4d6220 (their group pointer 0: the original's unset car price is then 0, as the
 * rebuild's) against garageBuyCar / garageSellCar */
static int testCars(int iters, long *calls, long *bad)
{
    static const HOOK hooks[] = {{0x4e8600, (void *)hPlr}, {0x43f310, (void *)hFind}, {0x4b5e50, (void *)hIdx},
                                 {0x4b5eb0, (void *)hValue}};
    enum { NH = sizeof(hooks) / sizeof(hooks[0]) };
    unsigned char saved[NH][5];
    PLAYER *a = (PLAYER *)calloc(1, sizeof(PLAYER)), *b = (PLAYER *)calloc(1, sizeof(PLAYER));
    int it, k, ra, rb;
    hookAll(hooks, NH, saved);
    for (it = 0; it < iters / 5 + 1; it++) {
        makeTable();
        for (k = 0; k < 2; k++) {
            randomProfile(a);
            *b = *a;
            s_plr = a, s_car = (int)(rnd() % 3), s_idx = 0, s_nFake = 0;
            ra = ORIG_FN(int(__cdecl *)(void *), k ? 0x4d6220 : 0x4d6190)(NULL);
            rb = k ? garageSellCar(b, s_car) : garageBuyCar(b, s_car);
            calls[5 + k]++;
            if (ra)
                s_changed[2 + k]++;
            if (ra != rb || memcmp(a, b, sizeof(PLAYER))) {
                if (bad[5 + k] < 3)
                    printf("  %s car %d: %d cash %d / %d cash %d\n", k ? "sellCar" : "buyCar", s_car, ra, a->points, rb,
                           b->points);
                bad[5 + k]++;
            }
        }
    }
    unhookAll(hooks, NH, saved);
    free(a);
    free(b);
    return 0;
}

static int test_garageDecisions(int iters)
{
    static const char *names[7] = {"upView 0x4d5050", "upView 0x4d6b60", "upView 0x4d7450", "upBuy 0x266 x3",
                                   "upSell 0x266 x3", "buyCar 0x4d6190", "sellCar 0x4d6220"};
    long calls[7] = {0}, bad[7] = {0};
    int fails = 0, k;
    testViews(iters, calls, bad);
    testAnswers(iters, calls, bad);
    testCars(iters, calls, bad);
    printf("  (cash moved: upgrade bought %ld, sold %ld; car bought %ld, sold %ld)\n", s_changed[0], s_changed[1],
           s_changed[2], s_changed[3]);
    for (k = 0; k < 7; k++)
        fails += report(names[k], calls[k], bad[k]);
    return fails;
}

int test_garage(int iters)
{
    static const struct {
        const char *name;
        unsigned addr;
        int level;
        int (*mine)(int, int, int *);
    } lfn[4] = {{"boostPrice 0x4a0220", 0x4a0220, 1, garageBoosterPrice},
                {"boostSell 0x4a02a0", 0x4a02a0, 1, garageBoosterSellPrice},
                {"resonPrice 0x4a0a80", 0x4a0a80, 1, garageEnginePrice},
                {"resonSell 0x4a0690", 0x4a0690, 1, garageEngineSellPrice}};
    unsigned char saved[5];
    long calls[7] = {0}, bad[7] = {0};
    int it, car, lv, k, fails = 0;
    PLAYER *p = (PLAYER *)calloc(1, sizeof(PLAYER));
    if (sizeof(PLAYER) != 0x27f8) {
        printf("garage: PLAYER is 0x%x bytes\n", (unsigned)sizeof(PLAYER));
        return 1;
    }
    jmpTo((void *)0x43ca90, (void *)hookIniInt, saved);
    for (it = 0; it < iters / 20 + 1; it++) {
        makeTable();
        for (car = -1; car <= 3; car++) {
            int a = 0x55aa55aa, b = 0x55aa55aa, ra, rb;
            ra = ORIG_FN(fn_price, 0x49fce0)(car, &a);
            rb = garageCarPrice(car, &b);
            calls[0]++;
            if (ra != rb || a != b)
                bad[0]++;
            a = b = 0x55aa55aa;
            ra = ORIG_FN(fn_price, 0x49fd30)(car, &a);
            rb = garageCarSellPrice(car, &b);
            calls[1]++;
            if (ra != rb || a != b)
                bad[1]++;
            for (lv = -1; lv <= 3; lv++)
                for (k = 0; k < 4; k++) {
                    a = b = 0x55aa55aa;
                    ra = ORIG_FN(fn_lprice, lfn[k].addr)(car, lv, &a);
                    rb = lfn[k].mine(car, lv, &b);
                    calls[2 + k]++;
                    if (ra != rb || a != b) {
                        if (bad[2 + k] < 3)
                            printf("  %s car %d level %d: %d %d / %d %d\n", lfn[k].name, car, lv, ra, a, rb, b);
                        bad[2 + k]++;
                    }
                }
        }
        for (k = 0; k < 10; k++) {
            int i, j, va, vb;
            for (i = 0; i < 3; i++) {
                p->cars[i].owned = (int)(rnd() % 2);
                for (j = 0; j < 4; j++)
                    p->cars[i].value[j] = (int)(rnd() % 7) - 1;
            }
            p->points = (int)(rnd() % 100000u);
            car = (int)(rnd() % 3);
            va = ORIG_FN(fn_value, 0x4d64f0)(p, car);
            vb = garageSellValue(p, car);
            calls[6]++;
            if (va != vb) {
                if (bad[6] < 3)
                    printf("  sellValue car %d: %d / %d\n", car, va, vb);
                bad[6]++;
            }
        }
    }
    fails += test_garageDecisions(iters);       /* (the ini reader still redirected) */
    restore((void *)0x43ca90, saved);
    free(p);
    fails += report("carPrice 0x49fce0", calls[0], bad[0]);
    fails += report("carSell 0x49fd30", calls[1], bad[1]);
    for (k = 0; k < 4; k++)
        fails += report(lfn[k].name, calls[2 + k], bad[2 + k]);
    fails += report("sellValue 0x4d64f0", calls[6], bad[6]);
    return fails;
}
