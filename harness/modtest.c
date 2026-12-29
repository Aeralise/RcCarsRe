/* Tests of the mod support's leaf decoders (not functions of the original, so they are checked against independent
 * references instead of the mapped exe):
 *   infRaw     raw deflate streams made by Python's zlib (dynamic, two fixed and stored blocks; modtest_vec.h), the
 *              CRC-32 of the output against zlib's; a cut stream must fail
 *   ddsBlocks  1024 LCG blocks of each of BC1, BC2, BC3, BC4, BC5 and BC7 (BC7: the mode cycling 0 .. 7) decoded,
 *              the CRC-32 of the R, G, B, A output (block by block) against Pillow 12.2's BCn decoder's output
 *              (scratch script vec.py, 2026-11-15); bit-exact
 *   ddsDecode  a hand-made A8R8G8B8 DDS with two mip levels and a six-face cube map */
#include <stdio.h>
#include <string.h>
#include "inflate.h"
#include "dds.h"
#include "mem.h"
#include "modtest_vec.h"

static int report(const char *name, long calls, long bad)
{
    printf("%-20s %7ld calls  %7ld bit-exact  %5ld bad  %s\n", name, calls, calls - bad, bad, bad ? "FAIL" : "ok");
    return bad ? 1 : 0;
}

static int infCase(const unsigned char *src, size_t n, size_t len, unsigned crc)
{
    unsigned char out[4096];
    size_t got = 0;
    if (!infRaw(src, n, out, sizeof(out), &got) || got != len || infCrc32(0, out, got) != crc)
        return 0;
    return 1;
}

static unsigned s_seed;
static unsigned char rbyte(void)
{
    s_seed = s_seed * 1103515245u + 12345u;
    return (unsigned char)(s_seed >> 16);
}

static void put32(unsigned char *p, unsigned v)
{
    p[0] = (unsigned char)v;
    p[1] = (unsigned char)(v >> 8);
    p[2] = (unsigned char)(v >> 16);
    p[3] = (unsigned char)(v >> 24);
}

int test_mods(int iters)
{
    static const int kinds[6] = {1, 2, 3, 4, 5, 7}, sizes[6] = {8, 16, 16, 8, 16, 16};
    static const unsigned crcs[6] = {0x927fa829u, 0x04973614u, 0xfdac7e4du, 0x5158a236u, 0x37acc483u, 0x841e724bu};
    long calls = 0, bad = 0;
    int fails = 0, k, n, i;
    unsigned char out[16];
    size_t got;
    (void)iters;
    calls += 5;
    bad += !infCase(s_inf_dyn, sizeof(s_inf_dyn), INF_DYN_LEN, INF_DYN_CRC);
    bad += !infCase(s_inf_fixed, sizeof(s_inf_fixed), INF_FIXED_LEN, INF_FIXED_CRC);
    bad += !infCase(s_inf_fixed2, sizeof(s_inf_fixed2), INF_FIXED2_LEN, INF_FIXED2_CRC);
    bad += !infCase(s_inf_stored, sizeof(s_inf_stored), INF_STORED_LEN, INF_STORED_CRC);
    bad += infRaw(s_inf_dyn, sizeof(s_inf_dyn) / 2, out, sizeof(out), &got) != 0;    /* cut: must fail */
    fails += report("infRaw", calls, bad);

    calls = bad = 0;
    for (k = 0; k < 6; k++) {
        unsigned crc = 0;
        unsigned char blk[16], px[64];
        s_seed = 1000u + (unsigned)kinds[k];
        for (n = 0; n < 1024; n++) {
            for (i = 0; i < sizes[k]; i++)
                blk[i] = rbyte();
            if (kinds[k] == 7) {
                int mode = n % 8;
                blk[0] = (unsigned char)((blk[0] & ~((1 << (mode + 1)) - 1)) | (1 << mode));
            }
            ddsDecodeBlock(kinds[k], blk, px);
            crc = infCrc32(crc, px, 64);
        }
        calls++;
        if (crc != crcs[k])
            bad++;
    }
    fails += report("ddsDecodeBlock", calls, bad);

    calls = bad = 0;
    {   /* A8R8G8B8 4 x 2 with 2 levels; then the same as a cube of 2 x 2 faces */
        unsigned char f[128 + 6 * (16 + 4) * 4];
        DDSIMAGE img;
        char err[128];
        int ok;
        memset(f, 0, sizeof(f));
        memcpy(f, "DDS ", 4);
        put32(f + 4, 124);
        put32(f + 8, 0x1 | 0x2 | 0x4 | 0x1000 | 0x20000);
        put32(f + 12, 2);                   /* height */
        put32(f + 16, 4);                   /* width */
        put32(f + 28, 2);                   /* mips */
        put32(f + 76, 32);
        put32(f + 80, 0x41);                /* RGB | alpha pixels */
        put32(f + 88, 32);
        put32(f + 92, 0xff0000);
        put32(f + 96, 0xff00);
        put32(f + 100, 0xff);
        put32(f + 104, 0xff000000u);
        for (i = 0; i < 10 * 4; i++)
            f[128 + i] = (unsigned char)(i * 7 + 1);
        ok = ddsDecode(f, 128 + 40, &img, err, sizeof(err));
        calls++;
        /* level 0 pixel 1 (bytes 4 .. 7 of the file data are B, G, R, A already); level 1 is 2 x 1 */
        if (!ok || img.width != 4 || img.height != 2 || img.mips != 2 || img.faces != 1 ||
            memcmp(img.level[0][0] + 4, f + 128 + 4, 4) || memcmp(img.level[0][1], f + 128 + 32, 8))
            bad++;
        if (ok)
            ddsFree(&img);
        put32(f + 12, 2);
        put32(f + 16, 2);
        put32(f + 112, 0x200 | 0xfc00);     /* cube, all faces */
        for (i = 0; i < 6 * 5 * 4; i++)
            f[128 + i] = (unsigned char)(i * 13 + 5);
        ok = ddsDecode(f, 128 + 6 * 5 * 4, &img, err, sizeof(err));
        calls++;
        if (!ok || img.faces != 6 || img.mips != 2 || memcmp(img.level[5][0], f + 128 + 5 * 20, 16) ||
            memcmp(img.level[3][1], f + 128 + 3 * 20 + 16, 4))
            bad++;
        if (ok)
            ddsFree(&img);
        calls++;                            /* a cut file must fail */
        if (ddsDecode(f, 100, &img, err, sizeof(err)))
            bad++;
    }
    fails += report("ddsDecode", calls, bad);
    return fails;
}
