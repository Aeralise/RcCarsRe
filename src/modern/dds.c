/* DirectDraw Surface reader for mod textures (not in the original game). Formats: BC1 (DXT1), BC2 (DXT2 / DXT3),
 * BC3 (DXT4 / DXT5), BC4 (ATI1 / BC4U), BC5 (ATI2 / BC5U), BC7 (DX10 header), and uncompressed RGB / RGBA /
 * luminance / alpha surfaces described by bit masks (A8R8G8B8, X8R8G8B8, A8B8G8R8, R8G8B8, R5G6B5, A1R5G5B5,
 * A4R4G4B4, L8, A8L8, A8 ..) or by a DX10 format. Mip levels and cube maps (6 faces) are kept; volume textures
 * are not supported. Everything is decoded to B, G, R, A bytes. The BC7 partition tables were checked against an
 * independent decoder (harness\modtest.c, the vectors made with Pillow's BCn decoder). BC4 decodes to grey, BC5
 * to red / green with blue 0; sRGB formats are taken as they are (the game's pipeline has no sRGB). */
#include <stdio.h>
#include <string.h>
#include "mem.h"
#include "dds.h"

static unsigned rd32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

/* ---- BC1 .. BC5 ---- */

static void color565(unsigned c, unsigned char *rgb)
{
    unsigned r = c >> 11 & 31, g = c >> 5 & 63, b = c & 31;
    rgb[0] = (unsigned char)(r << 3 | r >> 2);
    rgb[1] = (unsigned char)(g << 2 | g >> 4);
    rgb[2] = (unsigned char)(b << 3 | b >> 2);
}

/* the colour part of BC1 / BC2 / BC3; bc1: the 3-colour mode with transparent black when c0 <= c1 */
static void colorBlock(const unsigned char *b, unsigned char *rgba, int bc1)
{
    unsigned c0 = b[0] | b[1] << 8, c1 = b[2] | b[3] << 8, idx = rd32(b + 4);
    unsigned char pal[4][4];
    int i, k;
    color565(c0, pal[0]);
    color565(c1, pal[1]);
    pal[0][3] = pal[1][3] = pal[2][3] = pal[3][3] = 255;
    for (k = 0; k < 3; k++) {
        if (c0 > c1 || !bc1) {
            pal[2][k] = (unsigned char)((2 * pal[0][k] + pal[1][k]) / 3);
            pal[3][k] = (unsigned char)((pal[0][k] + 2 * pal[1][k]) / 3);
        } else {
            pal[2][k] = (unsigned char)((pal[0][k] + pal[1][k]) / 2);
            pal[3][k] = 0;
        }
    }
    if (bc1 && c0 <= c1)
        pal[3][3] = 0;
    for (i = 0; i < 16; i++)
        memcpy(rgba + i * 4, pal[idx >> (2 * i) & 3], 4);
}

/* the 8-value interpolated alpha block of BC3 / BC4 / BC5 into channel ch */
static void alphaBlock(const unsigned char *b, unsigned char *rgba, int ch)
{
    unsigned a0 = b[0], a1 = b[1], v[8];
    unsigned long long bitsIdx = 0;
    int i;
    for (i = 0; i < 6; i++)
        bitsIdx |= (unsigned long long)b[2 + i] << (8 * i);
    v[0] = a0;
    v[1] = a1;
    if (a0 > a1)
        for (i = 1; i < 7; i++)
            v[i + 1] = ((7 - i) * a0 + i * a1) / 7;
    else {
        for (i = 1; i < 5; i++)
            v[i + 1] = ((5 - i) * a0 + i * a1) / 5;
        v[6] = 0;
        v[7] = 255;
    }
    for (i = 0; i < 16; i++)
        rgba[i * 4 + ch] = (unsigned char)v[bitsIdx >> (3 * i) & 7];
}

/* ---- BC7 ---- */

static const unsigned short s_part2[64] = {
    0xcccc, 0x8888, 0xeeee, 0xecc8, 0xc880, 0xfeec, 0xfec8, 0xec80, 0xc800, 0xffec, 0xfe80, 0xe800, 0xffe8, 0xff00,
    0xfff0, 0xf000, 0xf710, 0x008e, 0x7100, 0x08ce, 0x008c, 0x7310, 0x3100, 0x8cce, 0x088c, 0x3110, 0x6666, 0x366c,
    0x17e8, 0x0ff0, 0x718e, 0x399c, 0xaaaa, 0xf0f0, 0x5a5a, 0x33cc, 0x3c3c, 0x55aa, 0x9696, 0xa55a, 0x73ce, 0x13c8,
    0x324c, 0x3bdc, 0x6996, 0xc33c, 0x9966, 0x0660, 0x0272, 0x04e4, 0x4e40, 0x2720, 0xc936, 0x936c, 0x39c6, 0x639c,
    0x9336, 0x9cc6, 0x817e, 0xe718, 0xccf0, 0x0fcc, 0x7744, 0xee22};

static const unsigned s_part3[64] = {   /* 2 bits per pixel */
    0xaa685050u, 0x6a5a5040u, 0x5a5a4200u, 0x5450a0a8u, 0xa5a50000u, 0xa0a05050u,
    0x5555a0a0u, 0x5a5a5050u, 0xaa550000u, 0xaa555500u, 0xaaaa5500u, 0x90909090u,
    0x94949494u, 0xa4a4a4a4u, 0xa9a59450u, 0x2a0a4250u, 0xa5945040u, 0x0a425054u,
    0xa5a5a500u, 0x55a0a0a0u, 0xa8a85454u, 0x6a6a4040u, 0xa4a45000u, 0x1a1a0500u,
    0x0050a4a4u, 0xaaa59090u, 0x14696914u, 0x69691400u, 0xa08585a0u, 0xaa821414u,
    0x50a4a450u, 0x6a5a0200u, 0xa9a58000u, 0x5090a0a8u, 0xa8a09050u, 0x24242424u,
    0x00aa5500u, 0x24924924u, 0x24499224u, 0x50a50a50u, 0x500aa550u, 0xaaaa4444u,
    0x66660000u, 0xa5a0a5a0u, 0x50a050a0u, 0x69286928u, 0x44aaaa44u, 0x66666600u,
    0xaa444444u, 0x54a854a8u, 0x95809580u, 0x96969600u, 0xa85454a8u, 0x80959580u,
    0xaa141414u, 0x96960000u, 0xaaaa1414u, 0xa05050a0u, 0xa0a5a5a0u, 0x96000000u,
    0x40804080u, 0xa9a8a9a8u, 0xaaaaaa44u, 0x2a4a5254u};

static const unsigned char s_anchor2[64] = {
    15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 2, 8, 2, 2, 8, 8, 15, 2, 8, 2, 2, 8, 8, 2, 2,
    15, 15, 6, 8, 2, 8, 15, 15, 2, 8, 2, 2, 2, 15, 15, 6, 6, 2, 6, 8, 15, 15, 2, 2, 15, 15, 15, 15, 15, 2, 2, 15};
static const unsigned char s_anchor3a[64] = {
    3, 3, 15, 15, 8, 3, 15, 15, 8, 8, 6, 6, 6, 5, 3, 3, 3, 3, 8, 15, 3, 3, 6, 10, 5, 8, 8, 6, 8, 5, 15, 15,
    8, 15, 3, 5, 6, 10, 8, 15, 15, 3, 15, 5, 15, 15, 15, 15, 3, 15, 5, 5, 5, 8, 5, 10, 5, 10, 8, 13, 15, 12, 3, 3};
static const unsigned char s_anchor3b[64] = {
    15, 8, 8, 3, 15, 15, 3, 8, 15, 15, 15, 15, 15, 15, 15, 8, 15, 8, 15, 3, 15, 8, 15, 8, 3, 15, 6, 10, 15, 15, 10, 8,
    15, 3, 15, 10, 10, 8, 9, 10, 6, 15, 8, 15, 3, 6, 6, 8, 15, 3, 15, 15, 15, 15, 15, 15, 15, 15, 15, 15, 3, 15, 15, 8};

static const unsigned char s_w2[4] = {0, 21, 43, 64};
static const unsigned char s_w3[8] = {0, 9, 18, 27, 37, 46, 55, 64};
static const unsigned char s_w4[16] = {0, 4, 9, 13, 17, 21, 26, 30, 34, 38, 43, 47, 51, 55, 60, 64};

/* per mode: subsets, partition bits, rotation bits, index selection bit, colour bits, alpha bits, endpoint p-bits,
 * shared p-bits, index bits, second index bits */
static const unsigned char s_modes[8][10] = {
    {3, 4, 0, 0, 4, 0, 1, 0, 3, 0}, {2, 6, 0, 0, 6, 0, 0, 1, 3, 0}, {3, 6, 0, 0, 5, 0, 0, 0, 2, 0},
    {2, 6, 0, 0, 7, 0, 1, 0, 2, 0}, {1, 0, 2, 1, 5, 6, 0, 0, 2, 3}, {1, 0, 2, 0, 7, 8, 0, 0, 2, 2},
    {1, 0, 0, 0, 7, 7, 1, 0, 4, 0}, {2, 6, 0, 0, 5, 5, 1, 0, 2, 0}};

typedef struct BITS {
    const unsigned char *p;
    int pos;
} BITS;

static unsigned getBits(BITS *b, int n)
{
    unsigned v = 0;
    int i;
    for (i = 0; i < n; i++, b->pos++)
        v |= (unsigned)(b->p[b->pos >> 3] >> (b->pos & 7) & 1) << i;
    return v;
}

static unsigned char interp(unsigned a, unsigned b, unsigned w)
{
    return (unsigned char)((a * (64 - w) + b * w + 32) >> 6);
}

static const unsigned char *weights(int bits)
{
    return bits == 2 ? s_w2 : bits == 3 ? s_w3 : s_w4;
}

static void bc7Block(const unsigned char *blk, unsigned char *rgba)
{
    const unsigned char *m;
    unsigned ep[6][4], idx[16], idx2[16];
    int mode, ns, part = 0, rot = 0, isb = 0, cb, ab, n, i, k, s;
    BITS b;
    for (mode = 0; mode < 8 && !(blk[0] >> mode & 1); mode++)
        ;
    if (mode == 8) {
        memset(rgba, 0, 64);
        return;
    }
    m = s_modes[mode];
    b.p = blk;
    b.pos = mode + 1;
    ns = m[0];
    n = ns * 2;
    part = (int)getBits(&b, m[1]);
    rot = (int)getBits(&b, m[2]);
    isb = (int)getBits(&b, m[3]);
    cb = m[4];
    ab = m[5];
    for (k = 0; k < 3; k++)
        for (i = 0; i < n; i++)
            ep[i][k] = getBits(&b, cb);
    for (i = 0; i < n; i++)
        ep[i][3] = ab ? getBits(&b, ab) : 255;
    if (m[6]) {                                 /* a p-bit per endpoint */
        for (i = 0; i < n; i++) {
            unsigned p = getBits(&b, 1);
            for (k = 0; k < 3; k++)
                ep[i][k] = ep[i][k] << 1 | p;
            if (ab)
                ep[i][3] = ep[i][3] << 1 | p;
        }
    } else if (m[7]) {                          /* a p-bit per subset */
        for (s = 0; s < ns; s++) {
            unsigned p = getBits(&b, 1);
            for (i = s * 2; i < s * 2 + 2; i++) {
                for (k = 0; k < 3; k++)
                    ep[i][k] = ep[i][k] << 1 | p;
                if (ab)
                    ep[i][3] = ep[i][3] << 1 | p;
            }
        }
    }
    {
        int cbits = cb + (m[6] || m[7]), abits = ab + (ab && (m[6] || m[7]));
        for (i = 0; i < n; i++) {
            for (k = 0; k < 3; k++) {
                ep[i][k] <<= 8 - cbits;
                ep[i][k] |= ep[i][k] >> cbits;
            }
            if (ab) {
                ep[i][3] <<= 8 - abits;
                ep[i][3] |= ep[i][3] >> abits;
            }
        }
    }
    for (i = 0; i < 16; i++) {
        int anchor = i == 0;
        if (ns == 2 && i == s_anchor2[part])
            anchor = 1;
        if (ns == 3 && (i == s_anchor3a[part] || i == s_anchor3b[part]))
            anchor = 1;
        idx[i] = getBits(&b, m[8] - anchor);
    }
    if (m[9])
        for (i = 0; i < 16; i++)
            idx2[i] = getBits(&b, m[9] - (i == 0));
    for (i = 0; i < 16; i++) {
        unsigned char *px = rgba + i * 4;
        const unsigned *e0, *e1;
        s = ns == 2 ? (s_part2[part] >> i & 1) : ns == 3 ? (int)(s_part3[part] >> (2 * i) & 3) : 0;
        e0 = ep[s * 2];
        e1 = ep[s * 2 + 1];
        if (m[9]) {
            const unsigned char *wc = weights(isb ? m[9] : m[8]), *wa = weights(isb ? m[8] : m[9]);
            unsigned ic = isb ? idx2[i] : idx[i], ia = isb ? idx[i] : idx2[i];
            for (k = 0; k < 3; k++)
                px[k] = interp(e0[k], e1[k], wc[ic]);
            px[3] = interp(e0[3], e1[3], wa[ia]);
        } else {
            const unsigned char *w = weights(m[8]);
            for (k = 0; k < 4; k++)
                px[k] = interp(e0[k], e1[k], w[idx[i]]);
            if (!ab)
                px[3] = 255;
        }
        if (rot) {
            unsigned char t = px[3];
            px[3] = px[rot - 1];
            px[rot - 1] = t;
        }
    }
}

void ddsDecodeBlock(int kind, const unsigned char *blk, unsigned char rgba[64])
{
    int i;
    switch (kind) {
    case 1:
        colorBlock(blk, rgba, 1);
        break;
    case 2:
        colorBlock(blk + 8, rgba, 0);
        for (i = 0; i < 16; i++) {
            unsigned a = blk[i / 2] >> (4 * (i & 1)) & 15;
            rgba[i * 4 + 3] = (unsigned char)(a * 17);
        }
        break;
    case 3:
        colorBlock(blk + 8, rgba, 0);
        alphaBlock(blk, rgba, 3);
        break;
    case 4:
        alphaBlock(blk, rgba, 0);
        for (i = 0; i < 16; i++) {
            rgba[i * 4 + 1] = rgba[i * 4 + 2] = rgba[i * 4];
            rgba[i * 4 + 3] = 255;
        }
        break;
    case 5:
        alphaBlock(blk, rgba, 0);
        alphaBlock(blk + 8, rgba, 1);
        for (i = 0; i < 16; i++) {
            rgba[i * 4 + 2] = 0;
            rgba[i * 4 + 3] = 255;
        }
        break;
    case 7:
        bc7Block(blk, rgba);
        break;
    default:
        memset(rgba, 0, 64);
    }
}

/* ---- surfaces ---- */

typedef struct FMT {
    int block;                      /* BC kind (1 .. 7), 0 uncompressed */
    int bytes;                      /* bytes per block / per pixel */
    unsigned mask[4];               /* r, g, b, a of an uncompressed format */
    int lum;                        /* r mask is luminance */
    const char *name;
} FMT;

static int maskShift(unsigned m)
{
    int s = 0;
    if (!m)
        return 0;
    while (!(m & 1)) {
        m >>= 1;
        s++;
    }
    return s;
}

static unsigned char maskValue(unsigned v, unsigned m)
{
    unsigned max;
    if (!m)
        return 0;
    max = m >> maskShift(m);
    v = (v & m) >> maskShift(m);
    return (unsigned char)((v * 255 + max / 2) / max);
}

static void decodeLevel(const FMT *f, const unsigned char *src, int w, int h, unsigned char *dst)
{
    int x, y, i, j;
    if (f->block) {
        unsigned char px[64];
        int bw = (w + 3) / 4, bh = (h + 3) / 4;
        for (y = 0; y < bh; y++)
            for (x = 0; x < bw; x++, src += f->bytes) {
                ddsDecodeBlock(f->block, src, px);
                for (j = 0; j < 4 && y * 4 + j < h; j++)
                    for (i = 0; i < 4 && x * 4 + i < w; i++) {
                        const unsigned char *s = px + (j * 4 + i) * 4;
                        unsigned char *d = dst + ((size_t)(y * 4 + j) * w + x * 4 + i) * 4;
                        d[0] = s[2];
                        d[1] = s[1];
                        d[2] = s[0];
                        d[3] = s[3];
                    }
            }
        return;
    }
    for (y = 0; y < h; y++)
        for (x = 0; x < w; x++, src += f->bytes) {
            unsigned v = 0;
            unsigned char *d = dst + ((size_t)y * w + x) * 4;
            for (i = 0; i < f->bytes; i++)
                v |= (unsigned)src[i] << (8 * i);
            if (f->lum) {
                d[0] = d[1] = d[2] = maskValue(v, f->mask[0]);
            } else {
                d[2] = maskValue(v, f->mask[0]);
                d[1] = maskValue(v, f->mask[1]);
                d[0] = maskValue(v, f->mask[2]);
            }
            d[3] = f->mask[3] ? maskValue(v, f->mask[3]) : 255;
        }
}

static size_t levelBytes(const FMT *f, int w, int h)
{
    if (f->block)
        return (size_t)((w + 3) / 4) * (size_t)((h + 3) / 4) * (size_t)f->bytes;
    return (size_t)w * (size_t)h * (size_t)f->bytes;
}

static int dx10Format(unsigned dxgi, FMT *f)
{
    memset(f, 0, sizeof(*f));
    switch (dxgi) {
    case 70: case 71: case 72: f->block = 1; f->bytes = 8; f->name = "BC1"; return 1;
    case 73: case 74: case 75: f->block = 2; f->bytes = 16; f->name = "BC2"; return 1;
    case 76: case 77: case 78: f->block = 3; f->bytes = 16; f->name = "BC3"; return 1;
    case 79: case 80: f->block = 4; f->bytes = 8; f->name = "BC4"; return 1;
    case 82: case 83: f->block = 5; f->bytes = 16; f->name = "BC5"; return 1;
    case 97: case 98: case 99: f->block = 7; f->bytes = 16; f->name = "BC7"; return 1;
    case 27: case 28: case 29:              /* R8G8B8A8 */
        f->bytes = 4; f->mask[0] = 0xff; f->mask[1] = 0xff00; f->mask[2] = 0xff0000; f->mask[3] = 0xff000000u;
        f->name = "R8G8B8A8"; return 1;
    case 87: case 90: case 91:              /* B8G8R8A8 */
        f->bytes = 4; f->mask[0] = 0xff0000; f->mask[1] = 0xff00; f->mask[2] = 0xff; f->mask[3] = 0xff000000u;
        f->name = "B8G8R8A8"; return 1;
    case 88: case 92: case 93:              /* B8G8R8X8 */
        f->bytes = 4; f->mask[0] = 0xff0000; f->mask[1] = 0xff00; f->mask[2] = 0xff;
        f->name = "B8G8R8X8"; return 1;
    case 85:
        f->bytes = 2; f->mask[0] = 0xf800; f->mask[1] = 0x07e0; f->mask[2] = 0x001f; f->name = "B5G6R5"; return 1;
    case 86:
        f->bytes = 2; f->mask[0] = 0x7c00; f->mask[1] = 0x03e0; f->mask[2] = 0x001f; f->mask[3] = 0x8000;
        f->name = "B5G5R5A1"; return 1;
    case 115:
        f->bytes = 2; f->mask[0] = 0x0f00; f->mask[1] = 0x00f0; f->mask[2] = 0x000f; f->mask[3] = 0xf000;
        f->name = "B4G4R4A4"; return 1;
    case 61: case 62: case 63: case 64:
        f->bytes = 1; f->mask[0] = 0xff; f->lum = 1; f->name = "R8"; return 1;
    case 65:
        f->bytes = 1; f->mask[3] = 0xff; f->name = "A8"; return 1;
    }
    return 0;
}

static void setErr(char *err, int size, const char *msg, unsigned v)
{
    if (err && size > 0) {
        _snprintf(err, (size_t)size, msg, v);
        err[size - 1] = 0;
    }
}

void ddsFree(DDSIMAGE *img)
{
    int f, i;
    if (!img)
        return;
    for (f = 0; f < 6; f++)
        for (i = 0; i < DDS_MAX_MIPS; i++) {
            memFree(img->level[f][i]);
            img->level[f][i] = NULL;
        }
}

int ddsDecode(const unsigned char *buf, size_t size, DDSIMAGE *out, char *err, int errSize)
{
    unsigned flags, pfFlags, fourcc, caps2, mips, pos = 128;
    int w, h, faces = 1, f, i;
    FMT fmt;
    memset(out, 0, sizeof(*out));
    if (size < 128 || memcmp(buf, "DDS ", 4) || rd32(buf + 4) != 124) {
        setErr(err, errSize, "not a DDS file", 0);
        return 0;
    }
    flags = rd32(buf + 8);
    h = (int)rd32(buf + 12);
    w = (int)rd32(buf + 16);
    mips = (flags & 0x20000) && rd32(buf + 28) ? rd32(buf + 28) : 1;
    pfFlags = rd32(buf + 80);
    fourcc = rd32(buf + 84);
    caps2 = rd32(buf + 112);
    if (w <= 0 || h <= 0 || w > 16384 || h > 16384) {
        setErr(err, errSize, "DDS size %u out of range (1 .. 16384)", (unsigned)(w > h ? w : h));
        return 0;
    }
    if (caps2 & 0x200000) {
        setErr(err, errSize, "DDS volume textures are not supported", 0);
        return 0;
    }
    if (caps2 & 0x200)
        faces = 6;                          /* a cube map (a partial one is refused below) */
    memset(&fmt, 0, sizeof(fmt));
    if (pfFlags & 4) {                      /* FourCC */
        if (!memcmp(buf + 84, "DXT1", 4)) { fmt.block = 1; fmt.bytes = 8; fmt.name = "BC1"; }
        else if (!memcmp(buf + 84, "DXT2", 4) || !memcmp(buf + 84, "DXT3", 4)) { fmt.block = 2; fmt.bytes = 16; fmt.name = "BC2"; }
        else if (!memcmp(buf + 84, "DXT4", 4) || !memcmp(buf + 84, "DXT5", 4)) { fmt.block = 3; fmt.bytes = 16; fmt.name = "BC3"; }
        else if (!memcmp(buf + 84, "ATI1", 4) || !memcmp(buf + 84, "BC4U", 4)) { fmt.block = 4; fmt.bytes = 8; fmt.name = "BC4"; }
        else if (!memcmp(buf + 84, "ATI2", 4) || !memcmp(buf + 84, "BC5U", 4)) { fmt.block = 5; fmt.bytes = 16; fmt.name = "BC5"; }
        else if (!memcmp(buf + 84, "DX10", 4)) {
            unsigned misc, arr;
            if (size < 148) {
                setErr(err, errSize, "DDS DX10 header cut off", 0);
                return 0;
            }
            pos = 148;
            if (!dx10Format(rd32(buf + 128), &fmt)) {
                setErr(err, errSize, "DDS DXGI format %u is not supported", rd32(buf + 128));
                return 0;
            }
            if (rd32(buf + 132) != 3) {
                setErr(err, errSize, "DDS resource dimension %u is not supported (only 2D)", rd32(buf + 132));
                return 0;
            }
            misc = rd32(buf + 136);
            arr = rd32(buf + 140);
            faces = (misc & 4) ? 6 : 1;
            (void)arr;                      /* of an array only the first texture (or cube) is read */
        } else {
            setErr(err, errSize, "DDS FourCC 0x%08x is not supported", fourcc);
            return 0;
        }
    } else if (pfFlags & (0x40 | 0x20000 | 0x2)) {  /* RGB, luminance, alpha only */
        unsigned bitsPP = rd32(buf + 88);
        if (bitsPP != 8 && bitsPP != 16 && bitsPP != 24 && bitsPP != 32) {
            setErr(err, errSize, "DDS %u bits per pixel is not supported", bitsPP);
            return 0;
        }
        fmt.bytes = (int)bitsPP / 8;
        fmt.mask[0] = rd32(buf + 92);
        fmt.mask[1] = rd32(buf + 96);
        fmt.mask[2] = rd32(buf + 100);
        fmt.mask[3] = (pfFlags & 3) ? rd32(buf + 104) : 0;
        fmt.lum = (pfFlags & 0x20000) != 0;
        fmt.name = fmt.lum ? "luminance" : (pfFlags & 0x40) ? (fmt.mask[3] ? "RGBA" : "RGB") : "A8";
        if (!(pfFlags & 0x40) && !fmt.lum)
            fmt.mask[0] = fmt.mask[1] = fmt.mask[2] = 0;
    } else {
        setErr(err, errSize, "DDS pixel format flags 0x%x are not supported", pfFlags);
        return 0;
    }
    if (faces == 6 && !(pfFlags & 4 && pos == 148) && (caps2 & 0xfc00) != 0xfc00) {
        setErr(err, errSize, "DDS cube map without all six faces (caps2 0x%x)", caps2);
        return 0;
    }
    if (faces == 6 && w != h) {
        setErr(err, errSize, "DDS cube map faces are not square", 0);
        return 0;
    }
    if (mips > DDS_MAX_MIPS)
        mips = DDS_MAX_MIPS;
    out->width = w;
    out->height = h;
    out->faces = faces;
    out->format = fmt.name;
    for (f = 0; f < faces; f++) {
        unsigned fileMips = (flags & 0x20000) && rd32(buf + 28) ? rd32(buf + 28) : 1;
        for (i = 0; i < (int)fileMips; i++) {
            int lw = w >> i > 0 ? w >> i : 1, lh = h >> i > 0 ? h >> i : 1;
            size_t n = levelBytes(&fmt, lw, lh);
            if ((size_t)pos + n > size) {
                if (i == 0) {
                    ddsFree(out);
                    setErr(err, errSize, "DDS data cut off (face %u)", (unsigned)f);
                    return 0;
                }
                if ((unsigned)i < mips)     /* levels missing at the end: keep the ones there are */
                    mips = (unsigned)i;
                break;
            }
            if ((unsigned)i < mips) {
                out->level[f][i] = (unsigned char *)memAlloc((size_t)lw * lh * 4);
                if (!out->level[f][i]) {
                    ddsFree(out);
                    setErr(err, errSize, "out of memory", 0);
                    return 0;
                }
                decodeLevel(&fmt, buf + pos, lw, lh, out->level[f][i]);
            }
            pos += (unsigned)n;
        }
    }
    out->mips = (int)mips;
    for (f = 0; f < faces; f++)             /* every face must have the kept levels */
        for (i = 0; i < out->mips; i++)
            if (!out->level[f][i]) {
                out->mips = i;
                break;
            }
    if (out->mips < 1) {
        ddsFree(out);
        setErr(err, errSize, "DDS has no complete level", 0);
        return 0;
    }
    return 1;
}
