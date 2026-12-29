/* GMR_Slider's value steps (src\game\gmrsldmath.c) against the mapped original, the whole 0xcc-byte user data
 * compared after every call:
 *  - 0x4bae60 / 0x4baef0 / 0x4baf80 / 0x4bafd0 / 0x4bb020 with a NULL address (their notification 0x43f530 /
 *    0x43f4f0 and the sound 0x4ddcf0 refuse a NULL address and do nothing);
 *  - 0x4bad70 / 0x4bae00 through a made-up address (+0x04 the id '&SLD', +0x1c the user data). */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "peload.h"
#include "gmrslider.h"

static unsigned s_seed = 4021007;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (s_seed >> 8) & 0xffffff;
}

static int irand(int lo, int hi)
{
    return lo + (int)(rnd() % (unsigned)(hi - lo + 1));
}

static void randSlider(GMRSLIDER *s)
{
    unsigned char *b = (unsigned char *)s;
    int i;
    for (i = 0; i < (int)sizeof(*s); i++)
        b[i] = (unsigned char)rnd();
    s->min = irand(-50, 60);
    s->max = s->min + irand(rnd() % 13 == 0 ? -20 : 0, 300);
    s->step = rnd() % 11 == 0 ? irand(-3, 0) : irand(1, 40);
    s->value = irand(s->min - 30, s->max + 30);
    s->press = (float)irand(-10, 10) * 0.05f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

int test_sld(int iters)
{
    typedef void (__cdecl *f_step)(GMRSLIDER *, void *);
    typedef void (__cdecl *f_set)(GMRSLIDER *, void *, int);
    typedef int (__cdecl *f_range)(void *, int, int, int);
    typedef int (__cdecl *f_value)(void *, int);
    static const struct {
        const char *name;
        unsigned addr;
        int (*mine)(GMRSLIDER *);
    } steps[4] = {{"sldDec 0x4bae60", 0x4bae60, sldDec}, {"sldInc 0x4baef0", 0x4baef0, sldInc},
                  {"sldToMin 0x4baf80", 0x4baf80, sldToMin}, {"sldToMax 0x4bafd0", 0x4bafd0, sldToMax}};
    GMRSLIDER a, b;
    unsigned char addr[0x40];
    long calls, bad;
    int i, k, fails = 0, n = iters > 50000 ? 50000 : iters;

    for (k = 0; k < 4; k++) {
        calls = bad = 0;
        for (i = 0; i < n; i++) {
            randSlider(&a);
            b = a;
            ORIG_FN(f_step, steps[k].addr)(&a, NULL);
            steps[k].mine(&b);
            calls++;
            if (memcmp(&a, &b, sizeof(a)))
                bad++;
        }
        fails += line(steps[k].name, calls, bad);
    }

    calls = bad = 0;
    for (i = 0; i < n; i++) {
        int v;
        randSlider(&a);
        v = i % 9 == 0 ? a.value : irand(-80, 400);
        b = a;
        ORIG_FN(f_set, 0x4bb020)(&a, NULL, v);
        sldSetStepped(&b, v);
        calls++;
        if (memcmp(&a, &b, sizeof(a))) {
            if (bad < 4)
                printf("  stepped #%d: v %d step %d -> %d / %d\n", i, v, b.step, a.value, b.value);
            bad++;
        }
    }
    fails += line("sldSetStepped 4bb020", calls, bad);

    calls = bad = 0;
    memset(addr, 0, sizeof(addr));
    *(unsigned *)(addr + 4) = 0x26534c44u;          /* '&SLD' */
    for (i = 0; i < n; i++) {
        int lo = irand(-50, 60), hi = lo + irand(-20, 300), st = irand(-3, 40), v = irand(-100, 400);
        randSlider(&a);
        b = a;
        *(GMRSLIDER **)(addr + 0x1c) = &a;
        ORIG_FN(f_range, 0x4bad70)(addr, lo, hi, st);
        sldSetRange(&b, lo, hi, st);
        calls++;
        if (memcmp(&a, &b, sizeof(a)))
            bad++;
        ORIG_FN(f_value, 0x4bae00)(addr, v);
        sldSetValue(&b, v);
        calls++;
        if (memcmp(&a, &b, sizeof(a)))
            bad++;
    }
    fails += line("sldRange/Value 4bad70", calls, bad);
    return fails;
}
