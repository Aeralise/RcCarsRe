/* GMR_VSrollBar's geometry (src\game\gmrvsbmath.c) against the mapped original, the whole 0x188-byte user data and
 * the output compared bit for bit:
 *  - 0x4bdb00 (the parts' rectangles) through a made-up address (+0x04 the id '&VSB', +0x1c the user data, +0x20
 *    the rectangle read by 0x43eb60);
 *  - 0x4bde60 (the thumb's rectangle) with random parts, rows, rows shown and first rows. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "peload.h"
#include "gmrvsb.h"

static unsigned s_seed = 7300421;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (s_seed >> 8) & 0xffffff;
}

static int irand(int lo, int hi)
{
    return lo + (int)(rnd() % (unsigned)(hi - lo + 1));
}

static float frand(float lo, float hi)
{
    return lo + (hi - lo) * (float)rnd() / 16777215.0f;
}

static void randRect(float *r)
{
    r[0] = frand(-0.2f, 1.0f);
    r[1] = frand(-0.2f, 1.0f);
    r[2] = r[0] + (rnd() % 17 == 0 ? frand(-0.1f, 0.0f) : frand(0.0f, 0.3f));
    r[3] = r[1] + (rnd() % 17 == 0 ? frand(-0.1f, 0.0f) : frand(0.0f, 0.9f));
}

static void randVsb(GMRVSB *v)
{
    unsigned char *b = (unsigned char *)v;
    int i;
    for (i = 0; i < (int)sizeof(*v); i++)
        b[i] = (unsigned char)rnd();
    v->count = rnd() % 9 == 0 ? irand(-3, 3) : irand(0, 60);
    v->page = rnd() % 9 == 0 ? irand(-3, 3) : irand(1, 20);
    v->pos = irand(-2, v->count > 0 ? v->count + 2 : 3);
    v->top = frand(0.0f, 0.3f);
    v->bottom = 1.0f - v->top;
    randRect(v->up.rect);
    randRect(v->thumb.rect);
    if (rnd() % 4 == 0) {           /* a narrow bar: the thumb by the width */
        v->thumb.rect[2] = v->thumb.rect[0] + frand(0.0f, 0.02f);
    }
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %5ld bad  %s\n", name, calls, bad, bad ? "FAIL" : "ok");
    return bad != 0;
}

int test_vsb(int iters)
{
    typedef int (__cdecl *f_thumb)(GMRVSB *, float *);
    typedef int (__cdecl *f_layout)(void *);
    GMRVSB a, b;
    GMPADDR addr;
    float oa[4], ob[4];
    long calls = 0, bad = 0;
    int i, ra, rb, fails = 0, n = iters > 50000 ? 50000 : iters;

    for (i = 0; i < n; i++) {
        randVsb(&a);
        b = a;
        memset(oa, 0x55, sizeof(oa));
        memset(ob, 0x55, sizeof(ob));
        ra = ORIG_FN(f_thumb, 0x4bde60)(&a, oa);
        rb = vsbThumbRect(&b, ob);
        calls++;
        if (ra != rb || memcmp(oa, ob, sizeof(oa)) || memcmp(&a, &b, sizeof(a))) {
            if (bad < 4)
                printf("  thumb #%d: count %d page %d pos %d: %08x %08x / %08x %08x\n", i, b.count, b.page, b.pos,
                       *(unsigned *)&oa[1], *(unsigned *)&oa[3], *(unsigned *)&ob[1], *(unsigned *)&ob[3]);
            bad++;
        }
    }
    fails += line("vsbThumbRect 4bde60", calls, bad);

    calls = bad = 0;
    memset(&addr, 0, sizeof(addr));
    addr.magic = GMP_MAGIC;
    addr.id = GMP_FOURCC('&', 'V', 'S', 'B');
    for (i = 0; i < n; i++) {
        randVsb(&a);
        b = a;
        randRect(addr.rect);
        addr.user = &a;
        ra = ORIG_FN(f_layout, 0x4bdb00)(&addr);
        vsbLayout(&b, addr.rect);
        calls++;
        if (ra != 1 || memcmp(&a, &b, sizeof(a)))
            bad++;
        if (i % 3 == 0) {               /* and the thumb of the laid-out bar */
            ra = ORIG_FN(f_thumb, 0x4bde60)(&a, oa);
            rb = vsbThumbRect(&b, ob);
            calls++;
            if (ra != rb || memcmp(oa, ob, sizeof(oa)))
                bad++;
        }
    }
    fails += line("vsbLayout 4bdb00", calls, bad);
    return fails;
}
