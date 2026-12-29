/* tio tests against the mapped original: the pack decryption 0x421190 on random keys and data, among them keys
 * whose bytes turn 0 when the key is advanced (k * 3 + 1 = 0x100 for k = 0x55), which shortens the key cycle. */
#include <windows.h>
#include <stdio.h>
#include <string.h>
#include "peload.h"
#include "tio.h"
#include "csi.h"

typedef int (__cdecl *fn_decrypt)(const TIOPACK *, unsigned char *, int);

static unsigned s_seed = 777;
static unsigned rnd(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return s_seed >> 8;
}

/* csi* exports are __stdcall (YG in their decorated names) */
typedef int (__stdcall *fn_csiCheck)(const csiHEADER *);
typedef int (__stdcall *fn_csiReqMem)(const csiHEADER *, int);
typedef void (__stdcall *fn_csiGetPix)(const csiPICTURE *, int, int, int, imPIXEL *);
typedef void (__stdcall *fn_csiApply)(csiHEADER *, int);
typedef void (__stdcall *fn_csiFill)(csiPICTURE *, int, const imPIXEL *);

static int report(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  %s\n", name, calls, calls - bad, bad, bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
}

/* csi functions against the originals on the game's own textures (Textures.1 next to the mapped exe) */
static int test_csi(int iters)
{
    WIN32_FIND_DATAA fd;
    HANDLE h = FindFirstFileA("..\\..\\Textures.1\\*.csi", &fd);
    long cF = 0, bF = 0, cM = 0, bM = 0, cP = 0, bP = 0, cA = 0, bA = 0, cL = 0, bL = 0;
    int files = 0, fails = 0, k;
    if (h == INVALID_HANDLE_VALUE) {
        printf("  csi tests: no ..\\..\\Textures.1\\*.csi, skipped\n");
        return 0;
    }
    do {
        char path[MAX_PATH];
        csiPICTURE *p;
        if (files >= iters / 500 + 30)
            break;
        _snprintf(path, sizeof(path), "..\\..\\Textures.1\\%s", fd.cFileName);
        p = csiLoadPicture(path);
        cL++;
        if (!p) {
            bL++;
            continue;
        }
        files++;
        cF++;
        if (ORIG_FN(fn_csiCheck, 0x4416e0)(&p->h) != csiHeaderCheckFormat(&p->h))
            bF++;
        for (k = 1; k <= 8; k *= 2) {
            cM++;
            if (ORIG_FN(fn_csiReqMem, 0x441c20)(&p->h, k) != csiGetRequestMem(&p->h, k))
                bM++;
        }
        for (k = 0; k < 64; k++) {
            int mip = (int)(rnd() % p->h.mips), x = (int)(rnd() % (p->h.width >> mip ? p->h.width >> mip : 1)),
                y = (int)(rnd() % (p->h.height >> mip ? p->h.height >> mip : 1));
            imPIXEL a, b;
            memset(&a, 0x55, sizeof(a));
            memset(&b, 0x55, sizeof(b));
            ORIG_FN(fn_csiGetPix, 0x444230)(p, x, y, mip, &a);
            csiGetImPixel(p, x, y, mip, &b);
            cP++;
            if (memcmp(&a, &b, sizeof(a)))
                bP++;
        }
        csiDestroyImage(p);
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    for (k = -1; k <= CSI_FORMATS; k++) {          /* formats and flat fills (black / white) */
        csiHEADER a, b;
        int c;
        memset(&a, 0x33, sizeof(a));
        memset(&b, 0x33, sizeof(b));
        ORIG_FN(fn_csiApply, 0x441cb0)(&a, k);
        csiHeaderApplyFormat(&b, k);
        cA++;
        if (memcmp(&a, &b, sizeof(a)))
            bA++;
        if (k < 0 || k >= CSI_FORMATS)
            continue;
        a.width = a.height = 4;
        a.mips = 1;
        for (c = 0; c < 2; c++) {
            imPIXEL px = {(float)c, (float)c, (float)c, (float)c};
            csiPICTURE *pa = csiCreateImage(&a), *pb = csiCreateImage(&a);
            ORIG_FN(fn_csiFill, 0x442470)(pa, 0, &px);
            csiFill(pb, 0, &px);
            cA++;
            if (memcmp(pa->mip[0], pb->mip[0], 16 * a.bpp))
                bA++;
            csiDestroyImage(pa);
            csiDestroyImage(pb);
        }
    }
    printf("  csi tests on %d textures of ..\\..\\Textures.1\n", files);
    fails += report("csiLoadPicture", cL, bL);
    fails += report("csiHeaderCheckFormat", cF, bF);
    fails += report("csiGetRequestMem", cM, bM);
    fails += report("csiGetImPixel", cP, bP);
    fails += report("csiHeaderApply/Fill", cA, bA);
    return fails;
}

int test_tio(int iters)
{
    static TIOPACK pack;
    unsigned char a[600], b[600];
    long calls = 0, bad = 0;
    int i;
    pack.magic = TIO_PACK_MAGIC;
    for (i = 0; i < iters / 10 + 200; i++) {
        int len = (int)(rnd() % 31), n = (int)(rnd() % sizeof(a)), k, ra, rb;
        memset(pack.key, 0, sizeof(pack.key));
        if (i == 0)
            strcpy(pack.key, "CREATSTUDIOGames");
        else
            for (k = 0; k < len; k++)
                pack.key[k] = (char)(rnd() % 4 == 0 ? 0x55 : 1 + rnd() % 255);
        for (k = 0; k < n; k++)
            a[k] = b[k] = (unsigned char)rnd();
        ra = ORIG_FN(fn_decrypt, 0x421190)(&pack, a, n);
        rb = tioPackDecrypt(&pack, b, n);
        calls++;
        if (ra != rb || memcmp(a, b, (size_t)n))
            bad++;
    }
    printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  %s\n", "tioPackDecrypt", calls, calls - bad, bad,
           bad ? "FAIL" : "ok");
    return (bad ? 1 : 0) + test_csi(iters);
}
