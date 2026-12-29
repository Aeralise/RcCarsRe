/* Mod pictures (not in the original game; src\modern\modfs.c): PNG (and whatever else the Windows Imaging Component
 * reads) decoded through WIC, and the .csi file the game's texture loader (csi.c csiLoadPictureMem) reads, built
 * from B, G, R, A levels. The .csi gets the picture's own size, no power-of-two or size limit (the renderer creates
 * the D3D11 texture of that size, d3d8emu.c d8CreateTexture); its mip levels: the format's at most CSI_MAX_MIPS
 * (10, the header check 0x4452c0 takes no more), and no more than the smaller side halves to 1, because each level
 * of a .csi is a quarter of the one before (csiLoadPictureMem), which only holds while neither side has reached 1.
 *
 * High dynamic range pictures (2026-11-20, the user: an HDRI sky, "HDR és EXR"): Radiance .hdr (through stb_image)
 * and OpenEXR .exr (our own reader below: one part, scan lines, uncompressed / RLE / ZIPS / ZIP, half / float /
 * uint channels R G B or Y; PIZ, PXR24, B44, DWA and tiled or deep files are refused with the reason). The game's
 * textures are 8 bits a channel, so the light is brought into 0 .. 1 here: an automatic exposure (the luminance
 * 90 % of the picture stays under to 0.5: the bright sky near the horizon, not the sun; the race camera sees the
 * lowest 25 degrees of the sky, and 0.75 left them white), linear up to 0.7 and a soft shoulder above it (the sun
 * stays white instead of clipping hard), then the sRGB curve, as an 8-bit picture's texels are stored. The frame's own
 * tone mapping ([Graphics] ToneMap) then treats the sky like every other texture. */
#define COBJMACROS
#include <windows.h>
#ifdef _WIN32
#include <wincodec.h>
#else
/* (Linux) the pictures through stb_image (third_party\stb_headers, public domain / MIT): PNG, JPEG, BMP, TGA, GIF,
 * PSD, HDR, PIC, PNM; WIC's TIFF / ICO / JPEG XR are not read */
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "stb_image.h"
#endif
#ifdef _WIN32
/* (Windows) stb_image only for the Radiance .hdr pictures (imgHdrDecode below); WIC reads the rest */
#define STB_IMAGE_STATIC
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_HDR
#define STBI_NO_STDIO
#include "../../third_party/stb_headers/stb_image.h"
#endif
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "mem.h"
#include "csi.h"
#include "inflate.h"
#include "modconv.h"

static void setErr(char *err, int size, const char *msg, unsigned long v)
{
    if (err && size > 0) {
        _snprintf(err, (size_t)size, msg, v);
        err[size - 1] = 0;
    }
}

#ifndef _WIN32
int imgWicDecode(const void *data, size_t size, int *w, int *h, unsigned char **bgra, char *err, int errSize)
{
    int fw = 0, fh = 0, n = 0;
    size_t i;
    unsigned char *rgba = stbi_load_from_memory((const unsigned char *)data, (int)size, &fw, &fh, &n, 4);
    *bgra = NULL;
    if (!rgba) {
        setErr(err, errSize, "stb_image can't decode it (%lu)", 0);
        return 0;
    }
    if (!fw || !fh || fw > 16384 || fh > 16384) {
        setErr(err, errSize, "picture size %lu out of range (1 .. 16384, the D3D11 limit)",
               (unsigned long)(fw > fh ? fw : fh));
        stbi_image_free(rgba);
        return 0;
    }
    *bgra = (unsigned char *)memAlloc((size_t)fw * fh * 4);
    if (!*bgra) {
        setErr(err, errSize, "out of memory", 0);
        stbi_image_free(rgba);
        return 0;
    }
    for (i = 0; i < (size_t)fw * fh; i++) {     /* RGBA -> BGRA, as WIC's 32bppBGRA */
        (*bgra)[4 * i] = rgba[4 * i + 2];
        (*bgra)[4 * i + 1] = rgba[4 * i + 1];
        (*bgra)[4 * i + 2] = rgba[4 * i];
        (*bgra)[4 * i + 3] = rgba[4 * i + 3];
    }
    stbi_image_free(rgba);
    *w = fw;
    *h = fh;
    return 1;
}
#else
int imgWicDecode(const void *data, size_t size, int *w, int *h, unsigned char **bgra, char *err, int errSize)
{
    IWICImagingFactory *fac = NULL;
    IWICStream *st = NULL;
    IWICBitmapDecoder *dec = NULL;
    IWICBitmapFrameDecode *frame = NULL;
    IWICFormatConverter *conv = NULL;
    UINT fw = 0, fh = 0;
    HRESULT hr, co;
    int ok = 0;
    *bgra = NULL;
    co = CoInitializeEx(NULL, COINIT_APARTMENTTHREADED);
    hr = CoCreateInstance(&CLSID_WICImagingFactory, NULL, CLSCTX_INPROC_SERVER, &IID_IWICImagingFactory,
                          (void **)&fac);
    if (FAILED(hr)) {
        setErr(err, errSize, "WIC is not available (0x%08lx)", (unsigned long)hr);
        goto done;
    }
    if (FAILED(hr = IWICImagingFactory_CreateStream(fac, &st)) ||
        FAILED(hr = IWICStream_InitializeFromMemory(st, (BYTE *)data, (DWORD)size)) ||
        FAILED(hr = IWICImagingFactory_CreateDecoderFromStream(fac, (IStream *)st, NULL,
                                                               WICDecodeMetadataCacheOnDemand, &dec)) ||
        FAILED(hr = IWICBitmapDecoder_GetFrame(dec, 0, &frame)) ||
        FAILED(hr = IWICImagingFactory_CreateFormatConverter(fac, &conv)) ||
        FAILED(hr = IWICFormatConverter_Initialize(conv, (IWICBitmapSource *)frame, &GUID_WICPixelFormat32bppBGRA,
                                                   WICBitmapDitherTypeNone, NULL, 0.0,
                                                   WICBitmapPaletteTypeCustom)) ||
        FAILED(hr = IWICFormatConverter_GetSize(conv, &fw, &fh))) {
        setErr(err, errSize, "WIC can't decode it (0x%08lx)", (unsigned long)hr);
        goto done;
    }
    if (!fw || !fh || fw > 16384 || fh > 16384) {
        setErr(err, errSize, "picture size %lu out of range (1 .. 16384, the D3D11 limit)",
               (unsigned long)(fw > fh ? fw : fh));
        goto done;
    }
    *bgra = (unsigned char *)memAlloc((size_t)fw * fh * 4);
    if (!*bgra) {
        setErr(err, errSize, "out of memory", 0);
        goto done;
    }
    if (FAILED(hr = IWICFormatConverter_CopyPixels(conv, NULL, fw * 4, fw * fh * 4, *bgra))) {
        setErr(err, errSize, "WIC can't read the pixels (0x%08lx)", (unsigned long)hr);
        memFree(*bgra);
        *bgra = NULL;
        goto done;
    }
    *w = (int)fw;
    *h = (int)fh;
    ok = 1;
done:
    if (conv)
        IWICFormatConverter_Release(conv);
    if (frame)
        IWICBitmapFrameDecode_Release(frame);
    if (dec)
        IWICBitmapDecoder_Release(dec);
    if (st)
        IWICStream_Release(st);
    if (fac)
        IWICImagingFactory_Release(fac);
    if (SUCCEEDED(co))
        CoUninitialize();
    return ok;
}
#endif

/* level i + 1 from level i: the average of 2 x 2 texels (an odd last row / column is left out) */
static void halve(const unsigned char *s, int sw, int sh, unsigned char *d, int dw, int dh)
{
    int x, y, k;
    (void)sh;
    for (y = 0; y < dh; y++)
        for (x = 0; x < dw; x++) {
            const unsigned char *a = s + ((size_t)(2 * y) * sw + 2 * x) * 4, *b = a + (size_t)sw * 4;
            unsigned char *o = d + ((size_t)y * dw + x) * 4;
            for (k = 0; k < 4; k++)
                o[k] = (unsigned char)((a[k] + a[k + 4] + b[k] + b[k + 4] + 2) >> 2);
        }
}

void *imgMakeCsi(int w, int h, unsigned char *const *levels, int nLevels, unsigned *size)
{
    csiHEADER hd;
    unsigned char *out, *prev = NULL;
    size_t total = sizeof(hd), need, pos;
    int mips = 1, i, m = w < h ? w : h;
    while (mips < CSI_MAX_MIPS && (m >> mips) >= 1)
        mips++;
    need = (size_t)w * h;
    for (i = 0; i < mips; i++, need >>= 2)
        total += need * 4;
    if (total > 0x7ffffff0u || !(out = (unsigned char *)memCalloc(1, total + 1)))
        return NULL;
    memset(&hd, 0, sizeof(hd));
    csiHeaderApplyFormat(&hd, CSI_ARGB8888);
    /* a picture without any see-through pixel is marked (CSI_MOD_OPAQUE in the header's unused dword): tex.c then
     * does not count it as a texture with alpha. The game takes the alpha of a car's paint as the strength of its
     * reflection, so an opaque PNG (alpha 255 everywhere) made a mod's car a mirror. */
    if (nLevels > 0 && levels[0]) {
        size_t k, n = (size_t)w * h;
        for (k = 0; k < n && levels[0][k * 4 + 3] == 0xff; k++)
            ;
        if (k == n)
            hd.reserved04 = CSI_MOD_OPAQUE;
    }
    hd.dataOffset = sizeof(hd);
    hd.width = (unsigned)w;
    hd.height = (unsigned)h;
    hd.mips = (unsigned)mips;
    memcpy(out, &hd, sizeof(hd));
    pos = sizeof(hd);
    need = (size_t)w * h;
    for (i = 0; i < mips; i++, need >>= 2) {
        int lw = w >> i, lh = h >> i;
        unsigned char *dst = out + pos;
        if (i < nLevels && levels[i])
            memcpy(dst, levels[i], (size_t)lw * lh * 4);
        else if (prev)
            halve(prev, w >> (i - 1), h >> (i - 1), dst, lw, lh);
        prev = dst;
        pos += need * 4;                    /* (w * h >> 2i) >= lw * lh: the rest stays 0 */
    }
    *size = (unsigned)total;
    return out;
}

/* ---- high dynamic range pictures (.hdr, .exr) ---- */

int imgIsHdr(const void *data, size_t size)
{
    const unsigned char *d = (const unsigned char *)data;
    if (size >= 4 && d[0] == 0x76 && d[1] == 0x2f && d[2] == 0x31 && d[3] == 0x01)
        return 2;                           /* OpenEXR */
    if (size >= 10 && (!memcmp(d, "#?RADIANCE", 10) || !memcmp(d, "#?RGBE", 6)))
        return 1;
    return 0;
}

static float halfToFloat(unsigned h)
{
    unsigned s = (h >> 15) & 1, e = (h >> 10) & 0x1f, m = h & 0x3ff;
    float v;
    if (e == 0)
        v = (float)m * (1.0f / 16777216.0f);            /* m x 2^-24 */
    else if (e == 31)
        v = m ? 0.0f : 65504.0f;                        /* (NaN as black, infinity as the largest half) */
    else
        v = (float)ldexp(1.0 + m / 1024.0, (int)e - 15);
    return s ? -v : v;
}

static unsigned rdU32(const unsigned char *p)
{
    return p[0] | p[1] << 8 | p[2] << 16 | (unsigned)p[3] << 24;
}

/* EXR's RLE: a signed count byte; < 0: that many bytes as they are, else the next byte count + 1 times */
static int exrRle(const unsigned char *s, size_t n, unsigned char *d, size_t dn)
{
    size_t i = 0, o = 0;
    while (i < n) {
        int c = (signed char)s[i++];
        if (c < 0) {
            if (i + (size_t)-c > n || o + (size_t)-c > dn)
                return 0;
            memcpy(d + o, s + i, (size_t)-c);
            i += (size_t)-c, o += (size_t)-c;
        } else {
            if (i >= n || o + (size_t)c + 1 > dn)
                return 0;
            memset(d + o, s[i++], (size_t)c + 1);
            o += (size_t)c + 1;
        }
    }
    return o == dn;
}

/* the predictor and the byte interleaving every RLE / ZIP block of EXR has */
static void exrUnpredict(unsigned char *t, size_t n, unsigned char *out)
{
    size_t i, half = (n + 1) / 2;
    for (i = 1; i < n; i++)
        t[i] = (unsigned char)(t[i - 1] + t[i] - 128);
    for (i = 0; i < n; i++)
        out[i] = (i & 1) ? t[half + i / 2] : t[i / 2];
}

typedef struct EXRCH {
    char name[32];
    int type;                               /* 0 uint, 1 half, 2 float */
    int xs, ys;
} EXRCH;

static size_t lenIn(const unsigned char *s, size_t room)
{
    size_t l = 0;
    while (l < room && s[l])
        l++;
    return l;
}

/* an OpenEXR file as w x h x 3 linear floats (memAlloc'ed) */
static float *exrDecode(const unsigned char *d, size_t n, int *w, int *h, char *err, int errSize)
{
    EXRCH ch[16];
    int nch = 0, comp = -1, box[4] = {0, 0, -1, -1}, have = 0, lines, chunks, c, y, k;
    int want[3] = {-1, -1, -1};
    size_t pos = 8, lineBytes = 0, blockMax;
    unsigned ver;
    float *rgb = NULL;
    unsigned char *tmp = NULL, *blk = NULL;
    if (n < 8) {
        setErr(err, errSize, "shorter than an EXR header", 0);
        return NULL;
    }
    ver = rdU32(d + 4);
    if ((ver & 0xff) != 2 || (ver & 0x1a00)) {         /* 0x200 tiled, 0x800 deep, 0x1000 several parts */
        setErr(err, errSize, "an EXR of a kind not read here (version / flags %08lx: tiled, deep or multi-part)",
               (unsigned long)ver);
        return NULL;
    }
    while (pos < n && d[pos]) {             /* the attributes: name, type, size, value */
        const char *an = (const char *)d + pos, *at;
        size_t anLen = lenIn(d + pos, n - pos), atLen, sz;
        if (pos + anLen + 1 >= n)
            break;
        at = an + anLen + 1;
        atLen = lenIn(d + pos + anLen + 1, n - pos - anLen - 1);
        pos += anLen + 1 + atLen + 1;
        if (pos + 4 > n)
            break;
        sz = rdU32(d + pos);
        pos += 4;
        if (pos + sz > n)
            break;
        if (!strcmp(an, "channels") && !strcmp(at, "chlist")) {
            size_t q = pos;
            while (q < pos + sz && d[q] && nch < 16) {
                size_t l = lenIn(d + q, pos + sz - q);
                if (q + l + 1 + 16 > pos + sz)
                    break;
                lstrcpynA(ch[nch].name, (const char *)d + q, sizeof(ch[nch].name));
                q += l + 1;
                ch[nch].type = (int)rdU32(d + q);
                ch[nch].xs = (int)rdU32(d + q + 8);
                ch[nch].ys = (int)rdU32(d + q + 12);
                q += 16;
                nch++;
            }
            have |= 1;
        } else if (!strcmp(an, "compression") && sz >= 1) {
            comp = d[pos];
            have |= 2;
        } else if (!strcmp(an, "dataWindow") && sz >= 16) {
            for (k = 0; k < 4; k++)
                box[k] = (int)rdU32(d + pos + 4 * k);
            have |= 4;
        }
        pos += sz;
    }
    pos++;                                  /* (the header's closing zero byte) */
    if (have != 7 || !nch) {
        setErr(err, errSize, "an EXR header without channels, compression or data window (%lu)", (unsigned long)have);
        return NULL;
    }
    if (comp > 3) {                         /* 4 PIZ, 5 PXR24, 6 B44, 7 B44A, 8 DWAA, 9 DWAB */
        setErr(err, errSize, "EXR compression %lu (PIZ, PXR24, B44 or DWA) is not read here: save it as ZIP, ZIPS, "
               "RLE or none", (unsigned long)comp);
        return NULL;
    }
    *w = box[2] - box[0] + 1;
    *h = box[3] - box[1] + 1;
    if (*w <= 0 || *h <= 0 || *w > 16384 || *h > 16384) {
        setErr(err, errSize, "EXR picture size %lu out of range (1 .. 16384, the D3D11 limit)",
               (unsigned long)(*w > *h ? *w : *h));
        return NULL;
    }
    for (c = 0; c < nch; c++) {
        const char *nm = strrchr(ch[c].name, '.');  /* (a layer's "name.R": its last part) */
        nm = nm ? nm + 1 : ch[c].name;
        if (ch[c].xs != 1 || ch[c].ys != 1 || ch[c].type < 0 || ch[c].type > 2) {
            setErr(err, errSize, "EXR channel %lu is sub-sampled or of an unknown type", (unsigned long)c);
            return NULL;
        }
        lineBytes += (size_t)*w * (ch[c].type == 1 ? 2 : 4);
        if (!strcmp(nm, "R") && want[0] < 0)
            want[0] = c;
        else if (!strcmp(nm, "G") && want[1] < 0)
            want[1] = c;
        else if (!strcmp(nm, "B") && want[2] < 0)
            want[2] = c;
        else if (!strcmp(nm, "Y") && want[0] < 0 && want[1] < 0 && want[2] < 0)
            want[0] = want[1] = want[2] = c;
    }
    if (want[0] < 0 || want[1] < 0 || want[2] < 0) {
        setErr(err, errSize, "EXR without R, G, B (or Y) channels (%lu channels)", (unsigned long)nch);
        return NULL;
    }
    lines = comp == 3 ? 16 : 1;
    chunks = (*h + lines - 1) / lines;
    blockMax = lineBytes * (size_t)lines;
    rgb = (float *)memCalloc((size_t)*w * *h * 3, sizeof(float));
    tmp = (unsigned char *)memAlloc(blockMax);
    blk = (unsigned char *)memAlloc(blockMax);
    if (!rgb || !tmp || !blk) {
        setErr(err, errSize, "out of memory", 0);
        goto fail;
    }
    if (pos + (size_t)chunks * 8 > n) {
        setErr(err, errSize, "EXR offset table cut off", 0);
        goto fail;
    }
    for (k = 0; k < chunks; k++) {
        unsigned long long off = rdU32(d + pos + 8 * k) | (unsigned long long)rdU32(d + pos + 8 * k + 4) << 32;
        int y0, nl;
        size_t packed, raw;
        const unsigned char *src, *line;
        if (off + 8 > n) {
            setErr(err, errSize, "EXR block %lu outside the file", (unsigned long)k);
            goto fail;
        }
        y0 = (int)rdU32(d + off) - box[1];
        packed = rdU32(d + off + 4);
        src = d + off + 8;
        if (y0 < 0 || y0 >= *h || off + 8 + packed > n) {
            setErr(err, errSize, "EXR block %lu damaged", (unsigned long)k);
            goto fail;
        }
        nl = *h - y0 < lines ? *h - y0 : lines;
        raw = lineBytes * (size_t)nl;
        if (comp == 0 || packed == raw)     /* (a block that would not shrink is stored as it is) */
            memcpy(blk, src, raw < packed ? raw : packed);
        else if (comp == 1) {
            if (!exrRle(src, packed, tmp, raw)) {
                setErr(err, errSize, "EXR RLE block %lu damaged", (unsigned long)k);
                goto fail;
            }
            exrUnpredict(tmp, raw, blk);
        } else {
            size_t got = 0;
            if (packed < 2 || (src[0] & 0x0f) != 8 || !infRaw(src + 2, packed - 2, tmp, raw, &got) || got != raw) {
                setErr(err, errSize, "EXR ZIP block %lu damaged", (unsigned long)k);
                goto fail;
            }
            exrUnpredict(tmp, raw, blk);
        }
        for (y = 0; y < nl; y++) {          /* a line: every channel's samples, the channels in the header's order */
            float *row = rgb + (size_t)(y0 + y) * *w * 3;
            line = blk + lineBytes * (size_t)y;
            for (c = 0; c < nch; c++) {
                int sz = ch[c].type == 1 ? 2 : 4, x, j;
                for (j = 0; j < 3; j++)
                    if (want[j] == c)
                        for (x = 0; x < *w; x++) {
                            const unsigned char *p = line + (size_t)x * sz;
                            float v;
                            if (ch[c].type == 1)
                                v = halfToFloat(p[0] | p[1] << 8);
                            else if (ch[c].type == 2) {
                                unsigned u = rdU32(p);
                                memcpy(&v, &u, 4);
                            } else
                                v = (float)rdU32(p);
                            row[(size_t)x * 3 + j] = v;
                        }
                line += (size_t)*w * sz;
            }
        }
    }
    memFree(tmp);
    memFree(blk);
    return rgb;
fail:
    if (rgb)
        memFree(rgb);
    if (tmp)
        memFree(tmp);
    if (blk)
        memFree(blk);
    return NULL;
}

static int cmpFloat(const void *a, const void *b)
{
    float x = *(const float *)a, y = *(const float *)b;
    return x < y ? -1 : x > y;
}

static unsigned char toSrgb8(float v)
{
    v = v <= 0.0031308f ? v * 12.92f : 1.055f * (float)pow(v, 1.0 / 2.4) - 0.055f;
    return (unsigned char)(v <= 0.0f ? 0 : v >= 1.0f ? 255 : (int)(v * 255.0f + 0.5f));
}

int imgHdrDecode(const void *data, size_t size, int *w, int *h, unsigned char **bgra, char *err, int errSize)
{
    int kind = imgIsHdr(data, size), fw = 0, fh = 0, n = 0;
    float *rgb;
    size_t i, count;
    double ref, scale;
    *bgra = NULL;
    if (kind == 2)
        rgb = exrDecode((const unsigned char *)data, size, &fw, &fh, err, errSize);
    else if (kind == 1) {
        rgb = stbi_loadf_from_memory((const unsigned char *)data, (int)size, &fw, &fh, &n, 3);
        if (!rgb)
            setErr(err, errSize, "stb_image can't decode the Radiance picture (%lu)", 0);
        else if (fw > 16384 || fh > 16384) {
            setErr(err, errSize, "picture size %lu out of range (1 .. 16384, the D3D11 limit)",
                   (unsigned long)(fw > fh ? fw : fh));
            stbi_image_free(rgb);
            rgb = NULL;
        }
    } else {
        setErr(err, errSize, "neither a Radiance .hdr nor an OpenEXR picture (%lu)", 0);
        return 0;
    }
    if (!rgb)
        return 0;
    count = (size_t)fw * fh;
    {   /* the automatic exposure: the luminance that 90 % of the picture stays under (of at most 65536 samples) to
         * 0.5 - the bright sky, whatever share of the picture the dark ground has; the sun is above it */
        size_t step = count / 65536 + 1, m = 0;
        float *lum = (float *)memAlloc((count / step + 1) * sizeof(float));
        if (lum) {
            for (i = 0; i < count; i += step) {
                const float *p = rgb + i * 3;
                float l = 0.2126f * p[0] + 0.7152f * p[1] + 0.0722f * p[2];
                lum[m++] = l > 0.0f ? l : 0.0f;
            }
            qsort(lum, m, sizeof(float), cmpFloat);
            ref = m ? lum[(m * 9) / 10] : 1.0;
            memFree(lum);
        } else
            ref = 1.0;
    }
    scale = ref > 1e-6 ? 0.5 / ref : 256.0;
    if (scale < 1.0 / 256.0)
        scale = 1.0 / 256.0;
    if (scale > 256.0)
        scale = 256.0;
    *bgra = (unsigned char *)memAlloc(count * 4);
    if (*bgra)
        for (i = 0; i < count; i++) {
            int j;
            for (j = 0; j < 3; j++) {
                float v = rgb[i * 3 + j] * (float)scale;
                if (!(v > 0.0f))
                    v = 0.0f;
                if (v > 0.7f)               /* the shoulder: slope 1 at 0.7, towards 1 */
                    v = 0.7f + 0.3f * (1.0f - (float)exp(-(v - 0.7f) / 0.3f));
                (*bgra)[i * 4 + 2 - j] = toSrgb8(v);
            }
            (*bgra)[i * 4 + 3] = 0xff;
        }
    if (kind == 1)
        stbi_image_free(rgb);
    else
        memFree(rgb);
    if (!*bgra) {
        setErr(err, errSize, "out of memory", 0);
        return 0;
    }
    *w = fw;
    *h = fh;
    return 1;
}
