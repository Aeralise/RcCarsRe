/* The ghost car's paths against the original (src\game\ghost.c):
 *  - 0x501f20 the path's distance (random paths and ranges, invalid ones included), compared at double width;
 *  - 0x502c70 the frame's control byte (a stand-in car data block with random action flags);
 *  - 0x502d00 the recorder on random frame times (the 32 floats of 0x4f52f0 and the contact summary taken from the
 *    same stand-in car data block), the record and every frame byte compared;
 *  - 0x502070 the copy;
 *  - 0x502180 the .scg writer: random paths written by both into tio memory handles (the original's own 0x41d5c0,
 *    made current by its 0x41cbb0; the CRT sprintf 0x5461bb redirected to vsprintf), the bytes and the record
 *    compared. */
#include <windows.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "peload.h"
#include "rc_base.h"
#include "tio.h"
#include "ghost.h"

typedef double (__cdecl *fn_dist)(const CARREC *, int, int);
typedef void (__cdecl *fn_flags)(void *obj, unsigned char *out);
typedef void (__cdecl *fn_rec)(void *obj, CARREC *r, int force, float dt);
typedef void (__cdecl *fn_copy)(CARREC *, const CARREC *);
typedef int (__cdecl *fn_write)(void *obj, CARREC *r, unsigned cycle);
typedef void *(__cdecl *fn_initMem)(const void *, int, unsigned);
typedef int (__cdecl *fn_term)(void *);
typedef int (__cdecl *fn_seth)(void *);
typedef void *(__cdecl *fn_geth)(void);
typedef int (__cdecl *fn_init)(void);
typedef int (__cdecl *fn_tfsInit)(const char *);

static unsigned s_seed = 9137;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return s_seed >> 8;
}
static float rndf(float lo, float hi)
{
    return lo + (hi - lo) * (float)(rnd() & 0xffff) / 65535.0f;
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  %s\n", name, calls, calls - bad, bad, bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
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

static int __cdecl hookSprintf(char *buf, const char *fmt, ...)
{
    va_list ap;
    int r;
    va_start(ap, fmt);
    r = vsprintf(buf, fmt, ap);
    va_end(ap);
    return r;
}

/* the stand-in car: obj + 0xe8 -> car data (0xe800 bytes) */
static unsigned char s_obj[0x100];
static unsigned char *s_car;
static unsigned long s_bytes;

static void randPath(CARREC *r, int n, int nt)
{
    int i;
    memset(r, 0, sizeof(*r));
    r->count = n;
    r->frames = (float *)calloc((size_t)n + 1, 0x88);
    r->table = (float *)calloc((size_t)nt + 1, 0xc);
    r->nTable = nt;
    r->frame = (int)(rnd() % 50);
    r->time = rndf(-5.0f, 500.0f);
    for (i = 0; i < n * GHOST_FRAME_FLOATS; i++)
        r->frames[i] = rndf(-300.0f, 300.0f);
    for (i = 0; i < n; i++)
        r->frames[i * GHOST_FRAME_FLOATS] = (float)i * rndf(0.01f, 0.05f);
    for (i = 0; i < nt * 3; i++)
        ((unsigned *)r->table)[i] = rnd() << 8 ^ rnd();
}

/* 0x4f52f0's 32 floats out of the stand-in car data */
static void stateOf(const unsigned char *car, float *s)
{
    int i;
    memcpy(s, car + 0x5884, 7 * 4);
    memcpy(s + 7, car + 0x58f8, 6 * 4);
    for (i = 0; i < 6; i++) {
        s[13 + i] = *(const float *)(car + 0x595c + i * 0x68);
        s[19 + i] = *(const float *)(car + 0x5970 + i * 0x68);
        s[26 + i] = *(const float *)(car + 0x5974 + i * 0x68);
    }
    s[25] = *(const float *)(car + 0x5c6c);
}

static unsigned flagsOf(const unsigned char *car)
{
    return ghostFrameFlags(car[0x576c], car[0x5774], car[0x577c], *(const int *)(car + 0x57ec),
                           *(const int *)(car + 0x573c), car[0x575c], car[0x5764]);
}

static void randCar(void)
{
    static const int offs[7] = {0x576c, 0x5774, 0x577c, 0x57ec, 0x573c, 0x575c, 0x5764};
    int i;
    for (i = 0x5884; i < 0x5d00; i += 4)
        *(float *)(s_car + i) = rndf(-50.0f, 50.0f);
    for (i = 0; i < 7; i++)
        *(int *)(s_car + offs[i]) = rnd() % 3 == 0 ? (int)(rnd() & 0xff) : 0;
    *(int *)(s_car + 0x4554) = rnd() % 4 == 0 ? (int)(rnd() % 30 + 1) : 0;
    *(int *)(s_car + 0x4558) = (int)(rnd() & 1);
    *(float *)(s_car + 0x455c) = rndf(0.0f, 90.0f);
}

int test_ghost(int iters)
{
    long cD = 0, bD = 0, cF = 0, bF = 0, cR = 0, bR = 0, cC = 0, bC = 0, cW = 0, bW = 0, cL = 0, bL = 0;
    int i, fails = 0;
    unsigned char savedSpr[5];
    s_car = (unsigned char *)calloc(1, 0xe800);
    *(unsigned char **)(s_obj + 0xe8) = s_car;

    /* 0x501f20 */
    for (i = 0; i < iters / 4 + 2000; i++) {
        CARREC r;
        int n = (int)(rnd() % 40) + 1, a = (int)(rnd() % (unsigned)(n + 4)) - 2, b = (int)(rnd() % (unsigned)(n + 4)) - 2;
        double x, y;
        randPath(&r, n, 0);
        if (rnd() % 8 == 0)
            b = a;
        x = ORIG_FN(fn_dist, 0x501f20)(&r, a, b);
        y = ghostDistance(&r, a, b);
        cD++;
        if (memcmp(&x, &y, sizeof(x))) {
            if (bD < 3)
                printf("  ghostDistance n %d %d -> %d: orig %.17g, rebuild %.17g\n", n, a, b, x, y);
            bD++;
        }
        free(r.frames);
        free(r.table);
    }
    fails += line("ghostDistance", cD, bD);

    /* 0x502c70 */
    for (i = 0; i < iters / 4 + 2000; i++) {
        unsigned char o = 0x5a;
        randCar();
        ORIG_FN(fn_flags, 0x502c70)(s_obj, &o);
        cF++;
        if (o != (unsigned char)flagsOf(s_car)) {
            if (bF < 3)
                printf("  ghostFrameFlags #%d: orig %02x, rebuild %02x\n", i, o, flagsOf(s_car));
            bF++;
        }
    }
    fails += line("ghostFrameFlags", cF, bF);

    /* 0x502d00 */
    for (i = 0; i < iters / 400 + 60; i++) {
        CARREC a, b;
        int k, steps = (int)(rnd() % 300) + 1, cap = (int)(rnd() % 120) + 1;
        float st[32];
        unsigned hit[3];
        memset(&a, 0, sizeof(a));
        a.count = cap;
        a.frames = (float *)calloc((size_t)cap + 1, 0x88);
        a.table = (float *)calloc((size_t)cap * 4 + 1, 0xc);
        for (k = 0; k < (cap + 1) * GHOST_FRAME_FLOATS; k++)       /* the bytes a frame's flag dword keeps */
            ((unsigned *)a.frames)[k] = rnd();
        a.time = rnd() % 4 ? 0.0f : rndf(-1.0f, 2.0f);
        b = a;
        b.frames = (float *)malloc(((size_t)cap + 1) * 0x88);
        b.table = (float *)calloc((size_t)cap * 4 + 1, 0xc);
        memcpy(b.frames, a.frames, ((size_t)cap + 1) * 0x88);
        for (k = 0; k < steps; k++) {
            int force = rnd() % 10 == 0;
            float dt = rnd() % 7 == 0 ? rndf(0.0f, 0.02f) : rndf(0.001f, 0.06f);
            randCar();
            ORIG_FN(fn_rec, 0x502d00)(s_obj, &a, force, dt);
            stateOf(s_car, st);
            memcpy(hit, s_car + 0x4554, 12);
            ghostRecordAdd(&b, force, dt, st, flagsOf(s_car), hit);
        }
        cR++;
        if (a.frame != b.frame || memcmp(&a.time, &b.time, 4) || a.nTable != b.nTable ||
            memcmp(a.frames, b.frames, ((size_t)cap + 1) * 0x88) || memcmp(a.table, b.table, (size_t)a.nTable * 0xc)) {
            if (bR < 3)
                printf("  ghostRecordAdd #%d: frames %d / %d, time %g / %g, table %d / %d\n", i, a.frame, b.frame,
                       a.time, b.time, a.nTable, b.nTable);
            bR++;
        }
        free(a.frames);
        free(a.table);
        free(b.frames);
        free(b.table);
    }
    fails += line("ghostRecordAdd", cR, bR);

    /* 0x502070 */
    for (i = 0; i < iters / 400 + 100; i++) {
        CARREC s, d1, d2;
        int n = (int)(rnd() % 30) + 1, m = (int)(rnd() % 30) + 1;
        randPath(&s, n, (int)(rnd() % 10));
        randPath(&d1, m, 12);
        d2 = d1;
        d2.frames = (float *)malloc(((size_t)m + 1) * 0x88);
        d2.table = (float *)malloc(13 * 0xc);
        memcpy(d2.frames, d1.frames, ((size_t)m + 1) * 0x88);
        memcpy(d2.table, d1.table, 13 * 0xc);
        ORIG_FN(fn_copy, 0x502070)(&d1, &s);
        ghostRecCopy(&d2, &s);
        cC++;
        if (memcmp(d1.frames, d2.frames, ((size_t)m + 1) * 0x88) || memcmp(d1.table, d2.table, 13 * 0xc))
            bC++;
        free(s.frames), free(s.table), free(d1.frames), free(d1.table), free(d2.frames), free(d2.table);
    }
    fails += line("ghostRecCopy", cC, bC);

    /* 0x502180 */
    if (!ORIG(int, 0x70d630)) {                 /* the original's tio, by hand (as harness\plrtest.c) */
        ORIG(int, 0x70d630) = 1;
        ORIG(void *, 0x70d634) = calloc(1, 0x400);
        ORIG_FN(fn_init, 0x41cb30)();
        ORIG_FN(fn_tfsInit, 0x41a720)(NULL);
    }
    tioInit();
    jmpTo((void *)0x5461bb, (void *)hookSprintf, savedSpr);
    for (i = 0; i < iters / 400 + 100; i++) {
        CARREC a, b;
        int n = (int)(rnd() % 60) + 1, type = (int)(rnd() % 3), ra, rb2;
        unsigned cycle = rnd() % (unsigned)n;
        GHOSTPARTS parts;
        void *oh, *prev;
        TIOHANDLE *mh, *prevMine;
        unsigned osz;
        const unsigned char *om;
        randPath(&a, n, (int)(rnd() % 8));
        if (rnd() % 10 == 0)
            a.count = 0;
        b = a;
        *(int *)(s_car + 0x54) = type;
        parts.reson = (int)(rnd() % 4), parts.booster = (int)(rnd() % 4), parts.tires = (int)(rnd() % 4);
        parts.paint = (int)(rnd() % 4);
        memcpy(s_car + 0xe454 + type * 0xb0, &parts, sizeof(parts));
        prev = ORIG_FN(fn_geth, 0x41cbf0)();
        oh = ORIG_FN(fn_initMem, 0x41d5c0)(NULL, 0, 6);
        ORIG_FN(fn_seth, 0x41cbb0)(oh);
        ra = ORIG_FN(fn_write, 0x502180)(s_obj, &a, cycle);
        ORIG_FN(fn_seth, 0x41cbb0)(prev);
        prevMine = tioGetHandle();
        mh = tioInitMemory(NULL, 0, 6);
        tioSetHandle(mh);
        rb2 = ghostWrite(&b, cycle, type, &parts);
        tioSetHandle(prevMine);
        osz = *(unsigned *)((char *)oh + 0x23c);
        om = *(unsigned char **)((char *)oh + 0x22c);
        cW++;
        s_bytes += osz;
        if (ra != rb2 || osz != mh->size || (osz && memcmp(om, mh->mem, osz)) || memcmp(&a, &b, sizeof(a))) {
            if (bW < 3) {
                unsigned k = 0;
                while (k < osz && k < mh->size && om[k] == mh->mem[k])
                    k++;
                printf("  ghostWrite #%d: orig %d (%u bytes), rebuild %d (%u bytes), first difference at %u\n", i, ra,
                       osz, rb2, mh->size, k);
            }
            bW++;
        }
        if (osz && ra) {                        /* the original's bytes read back by ghostLoad */
            FILE *f = fopen("out\\ghosttest.scg", "wb");
            CARREC c;
            int lp = -1, pt = -1;
            if (f) {
                fwrite(om, 1, osz, f);
                fclose(f);
            }
            cL++;
            if (!ghostLoad("out\\ghosttest.scg", &c, &lp, &pt) || c.count != a.count || c.nTable != a.nTable ||
                memcmp(c.frames, a.frames, (size_t)a.count * 0x88) || memcmp(c.table, a.table, (size_t)a.nTable * 0xc) ||
                lp != (int)cycle || pt != parts.paint || c.booster != parts.booster || c.reson != parts.reson ||
                c.tires != parts.tires || c.frame || c.time != 0.0f)
                bL++;
            ghostRecFree(&c);
        }
        tiohTermHandle(mh);
        ORIG_FN(fn_term, 0x41d770)(oh);
        free(a.frames);
        free(a.table);
    }
    restore((void *)0x5461bb, savedSpr);
    printf("  (%lu bytes written by the original's 0x502180)\n", s_bytes);
    fails += line("ghostWrite", cW, bW);
    fails += line("ghostLoad", cL, bL);
    DeleteFileA("out\\ghosttest.scg");
    free(s_car);
    return fails;
}
