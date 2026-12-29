/* The player profile file against the original (src\game\plrfile.c):
 *  - the writer 0x4e7fe0: random profiles (names, faces of random sizes or none, money / score / times, the cars,
 *    the tracks' records with any bits, the last choices), written by the original and by the rebuild; the bytes
 *    and the profile afterwards (0x4e7fe0 takes the game system's track / car / 0x149afb8 into it) must be equal;
 *  - the reader 0x4e78b0: the original's own files (these profiles, and the game's ..\..\Players\*.scp) read by both;
 *    the profiles (all 0x27f8 bytes but the face pointer) and the face pictures must be equal; the game's files are
 *    also written again by the rebuild and must come back byte for byte.
 * The original's file layer is redirected in the mapped copy: its tioInitFile 0x41d380 opens a memory handle of the
 * original's own (0x41d5c0; for reading with the file's bytes), its tiohTermHandle 0x41d770 hands the written bytes
 * to the test first. Its tio is set up by hand (0x70d630 count, 0x70d634 message buffer, 0x41cb30 default handle). */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "peload.h"
#include "rc_base.h"
#include "tio.h"
#include "csi.h"
#include "mem.h"
#include "players.h"

typedef void *(__cdecl *fn_initMem)(const void *, int, unsigned);
typedef int (__cdecl *fn_term)(void *);
typedef int (__cdecl *fn_save)(const char *, void *);
typedef void *(__cdecl *fn_load)(const char *);
typedef int (__cdecl *fn_init)(void);
typedef int (__cdecl *fn_tfsInit)(const char *);
typedef void (__cdecl *fn_chf)(void *, unsigned, unsigned);

/* PLRDBG=1: progress lines (to find a crash) */
#define DBG(what, i) do { if (getenv("PLRDBG")) { printf("plrtest: %s %d\n", what, i); fflush(stdout); } } while (0)

static unsigned s_seed = 4242;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return s_seed >> 8;
}

/* ---- what plrfile.c needs from the game ---- */
static int s_gsTrack, s_gsCar, s_gsValue;
int gsGetTrack(void) { return s_gsTrack; }
int gsGetCar(void) { return s_gsCar; }
int gsGetValue(void) { return s_gsValue; }
int savesMayWrite(const char *path) { (void)path; return 1; }
csiPICTURE *plrDefaultFace(void) { return NULL; }      /* the original's 0x4e5ae0 has no faces here either */

/* ---- the hooks in the original ---- */
static unsigned char s_savedInit[5], s_savedTerm[5];
static unsigned char *s_out;
static int s_outSize;

static void jmpTo(void *at, void *to, unsigned char *saved)
{
    DWORD old;
    unsigned char code[5];
    int rel = (int)((unsigned char *)to - ((unsigned char *)at + 5));
    code[0] = 0xe9;
    memcpy(code + 1, &rel, 4);
    VirtualProtect(at, 5, PAGE_EXECUTE_READWRITE, &old);
    if (saved)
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

static void *__cdecl hookInitFile(const char *name, unsigned flags)
{
    if ((flags & 0xb) == 2)
        return ORIG_FN(fn_initMem, 0x41d5c0)(NULL, 0, flags);
    if ((flags & 0xb) == 1) {
        FILE *f = fopen(name, "rb");
        long n;
        void *d, *h;
        if (!f)
            return NULL;
        fseek(f, 0, SEEK_END);
        n = ftell(f);
        fseek(f, 0, SEEK_SET);
        d = malloc((size_t)n + 1);
        fread(d, 1, (size_t)n, f);
        fclose(f);
        h = ORIG_FN(fn_initMem, 0x41d5c0)(d, (int)n, flags);
        free(d);
        return h;
    }
    return NULL;
}

static int __cdecl hookTerm(void *h)
{
    int r;
    if (h && (*(unsigned *)((char *)h + 4) & 0xb) == 2) {
        unsigned size = *(unsigned *)((char *)h + 0x23c);
        unsigned char *mem = *(unsigned char **)((char *)h + 0x22c);
        free(s_out);
        s_out = (unsigned char *)malloc(size + 1);
        memcpy(s_out, mem, size);
        s_outSize = (int)size;
    }
    restore((void *)0x41d770, s_savedTerm);
    r = ORIG_FN(fn_term, 0x41d770)(h);
    jmpTo((void *)0x41d770, (void *)hookTerm, NULL);
    return r;
}

/* ---- files ---- */
static unsigned char *readAll(const char *path, int *size)
{
    FILE *f = fopen(path, "rb");
    unsigned char *d;
    long n;
    *size = 0;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = (unsigned char *)malloc((size_t)n + 1);
    *size = (int)fread(d, 1, (size_t)n, f);
    fclose(f);
    return d;
}

static void writeAll(const char *path, const unsigned char *d, int n)
{
    FILE *f = fopen(path, "wb");
    if (f) {
        fwrite(d, 1, (size_t)n, f);
        fclose(f);
    }
}

static int line(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  %s\n", name, calls, calls - bad, bad, bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
}

/* ---- random profiles ---- */
static void randBytes(void *p, int n)
{
    unsigned char *b = (unsigned char *)p;
    int i;
    for (i = 0; i < n; i++)
        b[i] = (unsigned char)rnd();
}

/* up to size - 2 characters: a name of 15 leaves its zero unread by 0x4e78b0's 16-byte read (0x4e7cd7), which then
 * reads the next chunk one byte early, so such a profile cannot be read back by the original either */
static void randName(char *s, int size)
{
    int n = 1 + (int)(rnd() % (unsigned)(size - 2)), i;
    for (i = 0; i < n; i++)
        s[i] = (char)(' ' + rnd() % 95);
    for (; i < size; i++)
        s[i] = 0;
}

static csiPICTURE *randFace(void)
{
    csiHEADER h;
    csiPICTURE *p;
    memset(&h, 0, sizeof(h));
    h.width = 1 + rnd() % 40;
    h.height = 1 + rnd() % 40;
    h.mips = 1;
    csiHeaderApplyFormat(&h, (int)(rnd() % 3));
    if (!(p = csiCreateImage(&h)))
        return NULL;
    randBytes(p->mip[0], (int)(h.width * h.height * h.bpp));
    return p;
}

/* a signalling NaN made quiet: the redirected original writes through its memory stream, whose float 0x41a3d0
 * quiets them (fld / fstp), while the rebuild's writer here goes to a file, whose float 0x419280 keeps the bits;
 * the memory float itself is compared on its own (memFloat below) */
static void quiet(float *f)
{
    unsigned v;
    memcpy(&v, f, 4);
    if ((v & 0x7f800000u) == 0x7f800000u && (v & 0x7fffffu))
        v |= 0x400000u;
    memcpy(f, &v, 4);
}

static PLAYER *randPlayer(void)
{
    PLAYER *p = (PLAYER *)calloc(1, sizeof(PLAYER));
    int t, k;
    randBytes(p, sizeof(PLAYER));
    quiet(&p->time);
    quiet(&p->value124);
    for (t = 0; t < 10; t++) {
        quiet(&p->tracks[t].best.time);
        quiet(&p->tracks[t].bestLap.time);
        for (k = 0; k < 20; k++)
            quiet(&p->tracks[t].races[k].time);
        quiet(&p->tracks[t].total);
        quiet(&p->tracks[t].value);
    }
    randName(p->name, sizeof(p->name));
    randName(p->name2, sizeof(p->name2));
    lstrcpynA(p->path, "Z:\\rcre_plrtest_none\\p.scp", sizeof(p->path));
    p->face = rnd() % 4 ? randFace() : NULL;
    return p;
}

static int samePlayer(const PLAYER *a, const PLAYER *b)
{
    PLAYER x = *a, y = *b;
    x.face = y.face = NULL;
    if (memcmp(&x, &y, sizeof(PLAYER)))
        return 0;
    if (!a->face != !b->face)
        return 0;
    if (a->face) {
        unsigned n = a->face->h.width * a->face->h.height * a->face->h.bpp;
        if (memcmp(&a->face->h, &b->face->h, sizeof(csiHEADER)) || memcmp(a->face->mip[0], b->face->mip[0], n))
            return 0;
    }
    return 1;
}

int test_plrfile(int iters)
{
    static const char *outPath = "out\\plrtest_w.scp", *rdPath = "out\\plrtest_r.scp";
    long cW = 0, bW = 0, cR = 0, bR = 0, cG = 0, bG = 0;
    int i, n, fails = 0;
    unsigned char *mine;
    WIN32_FIND_DATAA fd;
    HANDLE ff;

    /* the original's tio, by hand */
    ORIG(int, 0x70d630) = 1;
    ORIG(void *, 0x70d634) = calloc(1, 0x400);
    ORIG_FN(fn_init, 0x41cb30)();
    ORIG_FN(fn_tfsInit, 0x41a720)(NULL);    /* tfsInit: the name buffer 0x70c9c4 of tfsGetName / tfsAddExt */
    DBG("default handle", 0);
    jmpTo((void *)0x41d380, (void *)hookInitFile, s_savedInit);
    jmpTo((void *)0x41d770, (void *)hookTerm, s_savedTerm);
    tioInit();

    for (i = 0; i < iters / 100 + 60; i++) {
        PLAYER *a = randPlayer(), *b = (PLAYER *)malloc(sizeof(PLAYER));
        int ra, rb;
        memcpy(b, a, sizeof(PLAYER));
        s_gsTrack = (int)rnd(), s_gsCar = (int)rnd(), s_gsValue = (int)rnd();
        ORIG(int, 0x149af5c) = s_gsTrack;
        ORIG(int, 0x149af6c) = s_gsCar;
        ORIG(int, 0x149afb8) = s_gsValue;
        s_outSize = -1;
        DBG("save orig", i);
        ra = ORIG_FN(fn_save, 0x4e7fe0)(NULL, a);
        DBG("save rebuild", i);
        DeleteFileA(outPath);
        DeleteFileA("out\\plrtest_w.bak");
        rb = plrSaveFile(outPath, b);
        mine = readAll(outPath, &n);
        cW++;
        if (!ra || !rb || n != s_outSize || !mine || memcmp(mine, s_out, (size_t)n) || !samePlayer(a, b)) {
            if (bW < 3) {
                int k = 0;
                while (mine && k < n && k < s_outSize && mine[k] == s_out[k])
                    k++;
                printf("  plrSaveFile #%d: orig %d (%d bytes), rebuild %d (%d bytes), first difference at %d, "
                       "profiles %s\n", i, ra, s_outSize, rb, n, k, samePlayer(a, b) ? "equal" : "differ");
                if (mine && k + 4 <= n && k >= 6)
                    printf("    orig %02x %02x %02x %02x %02x %02x | %02x %02x %02x %02x, rebuild %02x %02x %02x %02x\n",
                           s_out[k - 6], s_out[k - 5], s_out[k - 4], s_out[k - 3], s_out[k - 2], s_out[k - 1],
                           s_out[k], s_out[k + 1], s_out[k + 2], s_out[k + 3], mine[k], mine[k + 1], mine[k + 2],
                           mine[k + 3]);
            }
            bW++;
        }
        free(mine);
        /* the original's bytes read back by both readers */
        if (s_out && s_outSize > 0) {
            PLAYER *pa, *pb;
            writeAll(rdPath, s_out, s_outSize);
            DBG("load orig", i);
            pa = (PLAYER *)ORIG_FN(fn_load, 0x4e78b0)(rdPath);
            DBG("load rebuild", i);
            writeAll(rdPath, s_out, s_outSize);
            pb = plrLoadFile(rdPath);
            cR++;
            if (!pa || !pb || !samePlayer(pa, pb)) {
                if (bR < 3)
                    printf("  plrLoadFile #%d: orig %p, rebuild %p\n", i, (void *)pa, (void *)pb);
                bR++;
            }
        }
        if (a->face)
            csiDestroyImage(a->face);
        free(a);
        free(b);
    }

    /* the game's own profiles: read by both, written again by the rebuild = the same bytes */
    ff = FindFirstFileA("..\\..\\Players\\*.scp", &fd);
    if (ff != INVALID_HANDLE_VALUE) {
        do {
            char src[MAX_PATH];
            unsigned char *orig;
            int on;
            PLAYER *pa, *pb;
            _snprintf(src, sizeof(src), "..\\..\\Players\\%s", fd.cFileName);
            if (!(orig = readAll(src, &on)))
                continue;
            writeAll(rdPath, orig, on);
            pa = (PLAYER *)ORIG_FN(fn_load, 0x4e78b0)(rdPath);
            writeAll(rdPath, orig, on);
            pb = plrLoadFile(rdPath);
            cG++;
            if (!pa || !pb || !samePlayer(pa, pb)) {
                printf("  %s: the readers differ\n", src);
                bG++;
            } else {
                /* written again with the choices it was saved with */
                s_gsTrack = pb->track, s_gsCar = pb->car, s_gsValue = pb->value27e0;
                DeleteFileA(outPath);
                DeleteFileA("out\\plrtest_w.bak");
                plrSaveFile(outPath, pb);
                mine = readAll(outPath, &n);
                cG++;
                if (!mine || n != on || memcmp(mine, orig, (size_t)n)) {
                    printf("  %s: written again, %d bytes instead of %d or different\n", src, n, on);
                    bG++;
                }
                free(mine);
            }
            free(orig);
        } while (FindNextFileA(ff, &fd));
        FindClose(ff);
    } else {
        printf("  plrfile: no ..\\..\\Players\\*.scp, the game's profiles skipped\n");
    }
    DeleteFileA(outPath);
    DeleteFileA(rdPath);
    DeleteFileA("out\\plrtest_w.bak");
    DeleteFileA("out\\plrtest_r.bak");

    {   /* the memory stream's float 0x41a3d0 (through 0x4181d0) on random bits, a third of them NaNs */
        void *oh = ORIG_FN(fn_initMem, 0x41d5c0)(NULL, 0, 6);
        TIOHANDLE *mh = tioInitMemory(NULL, 0, 6);
        long cF = 0, bF = 0;
        for (i = 0; i < iters / 10 + 500; i++) {
            unsigned v = rnd() << 16 ^ rnd();
            if (i % 3 == 0)
                v |= 0x7f800000u;
            ORIG_FN(fn_chf, 0x4181d0)(oh, 0x123, v);
            tiohbChWriteFloat(mh, 0x123, v);
        }
        cF = i;
        {
            unsigned osz = *(unsigned *)((char *)oh + 0x23c);
            const unsigned char *om = *(unsigned char **)((char *)oh + 0x22c);
            if (osz != mh->size || memcmp(om, mh->mem, osz))
                bF = cF;
        }
        tiohTermHandle(mh);
        fails += line("tio memory float", cF, bF);
    }
    restore((void *)0x41d380, s_savedInit);
    restore((void *)0x41d770, s_savedTerm);
    fails += line("plrSaveFile", cW, bW);
    fails += line("plrLoadFile", cR, bR);
    fails += line("plrFile(Players)", cG, bG);
    return fails;
}
