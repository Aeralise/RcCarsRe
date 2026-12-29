/* CREAT Studio images (csi*, 0x4414a0 - 0x445320). A .csi file is the 0xa0-byte header, a palette up to
 * dataOffset, then the mip levels (each w * h * bpp >> 2 * level bytes), top row first. Loading goes through tio,
 * so the textures of the Steam release's RCCars.pack load the same way as loose files. */
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"
#include "csi.h"

#ifdef _M_IX86
typedef char csipicture_size_check[sizeof(csiPICTURE) == 0xd0 ? 1 : -1];
#endif
typedef char csiheader_size_check[sizeof(csiHEADER) == 0xa0 ? 1 : -1];

int g_csiError;                     /* 0x57dcc0 */

/* 0x561188: id, bytes per pixel, channels, names, ranges */
static const struct {
    int id;
    unsigned bpp, channels;
    unsigned char names[8];
    unsigned short ranges[8];
} s_formats[CSI_FORMATS] = {
    {CSI_ARGB8888, 4, 4, "ARGB", {0x1f18, 0x1710, 0x0f08, 0x0700}},
    {CSI_ARGB4444, 2, 4, "ARGB", {0x0f0c, 0x0b08, 0x0704, 0x0300}},
    {CSI_RGB888, 3, 3, "RGB", {0x1710, 0x0f08, 0x0700}},
    {CSI_A8, 1, 1, "A", {0x0700}},
    {CSI_RGB332, 1, 3, "RGB", {0x0705, 0x0402, 0x0100}},
    {CSI_RGB565, 2, 3, "RGB", {0x0f0b, 0x0a05, 0x0400}},
    {CSI_ARGB8332, 2, 4, "ARGB", {0x0f08, 0x0705, 0x0402, 0x0100}},
    {CSI_ARGB1555, 2, 4, "ARGB", {0x0f0f, 0x0e0a, 0x0905, 0x0400}},
    {CSI_I8, 1, 1, "I", {0x0700}},
    {CSI_AI44, 1, 2, "AI", {0x0704, 0x0300}},
    {CSI_AI88, 2, 2, "AI", {0x0f08, 0x0700}},
};

static int rangeBits(unsigned short r)
{
    return r == 0xffff ? 0 : (r >> 8) - (r & 0xff) + 1;
}

static int rangeLow(unsigned short r)
{
    return r == 0xffff ? 0 : r & 0xff;
}

/* @ 0x4414a0  header copied, every mip level allocated (+ 3 bytes of slack) */
csiPICTURE *csiCreateImage(const csiHEADER *h)
{
    csiPICTURE *p = (csiPICTURE *)memCalloc(1, sizeof(csiPICTURE));
    unsigned size, i;
    if (!p)
        return NULL;
    p->h = *h;
    size = h->height * h->width;
    for (i = 0; i < h->mips && i < CSI_MAX_MIPS; i++, size >>= 2) {
        p->mip[i] = (unsigned char *)memCalloc(h->bpp, size + 3);
        if (!p->mip[i]) {
            while (i-- > 0)
                memFree(p->mip[i]);
            memFree(p);
            return NULL;
        }
    }
    return p;
}

/* @ 0x441650 */
void csiDestroyImage(csiPICTURE *p)
{
    unsigned i;
    if (!p)
        return;
    for (i = 0; i < p->h.mips && i < CSI_MAX_MIPS; i++) {
        memFree(p->mip[i]);
        p->mip[i] = NULL;
    }
    memFree(p->palette);
    memFree(p);
}

/* @ 0x441550 */
csiPICTURE *csiDuplicateImage(const csiPICTURE *src)
{
    csiPICTURE *p = csiCreateImage(&src->h);
    unsigned size, i;
    if (!p)
        return NULL;
    p->paletteSize = src->paletteSize;
    if (src->paletteSize) {
        p->palette = (unsigned char *)memCalloc(src->paletteSize, 1);
        if (!p->palette) {
            csiDestroyImage(p);
            return NULL;
        }
        memcpy(p->palette, src->palette, src->paletteSize);
    }
    size = src->h.bpp * src->h.height * src->h.width;
    for (i = 0; i < src->h.mips && i < CSI_MAX_MIPS; i++, size >>= 2)
        memcpy(p->mip[i], src->mip[i], size);
    return p;
}

/* @ 0x4416b0 */
unsigned char *csiGetMipmap(csiPICTURE *p, int mip)
{
    if (p && p->h.magic == CSI_MAGIC && mip >= 0 && (unsigned)mip < p->h.mips)
        return p->mip[mip];
    return NULL;
}

/* @ 0x4416e0  the CSI_* id of the header's pixel layout, -1 if it is not one of the table */
int csiHeaderCheckFormat(const csiHEADER *h)
{
    int i;
    if (!h || h->magic != CSI_MAGIC)
        return -1;
    for (i = 0; i < CSI_FORMATS; i++)
        if (h->bpp == s_formats[i].bpp && h->channels == s_formats[i].channels &&
            !memcmp(h->names, s_formats[i].names, 8) && !memcmp(h->ranges, s_formats[i].ranges, 16))
            return s_formats[i].id;
    return -1;
}

/* @ 0x441c20  bytes of all mip levels, each rounded up to align (1, 2, 4, 8) */
int csiGetRequestMem(const csiHEADER *h, int align)
{
    unsigned size, i;
    int total = 0;
    if (!h || h->magic != CSI_MAGIC)
        return 0;
    size = h->bpp * h->height * h->width;
    for (i = 0; i < h->mips; i++, size >>= 2) {
        switch (align) {
        case 1: total += (int)size; break;
        case 2: total += (int)((size + 1) & ~1u); break;
        case 4: total += (int)((size + 3) & ~3u); break;
        case 8: total += (int)((size + 7) & ~7u); break;
        default: return 0;
        }
    }
    return total;
}

/* @ 0x441cb0  the format's layout; width, height and mips are left to the caller */
void csiHeaderApplyFormat(csiHEADER *h, int format)
{
    int i;
    if (!h || format < 0 || format >= CSI_FORMATS)
        return;
    for (i = 0; i < CSI_FORMATS && s_formats[i].id != format; i++)
        ;
    if (i == CSI_FORMATS)
        return;
    h->magic = CSI_MAGIC;
    h->bpp = s_formats[i].bpp;
    h->channels = s_formats[i].channels;
    h->headerSize = 0xa0;
    memcpy(h->names, s_formats[i].names, 8);
    memcpy(h->ranges, s_formats[i].ranges, 16);
}

/* @ 0x4448f0  a pixel packed into the header's layout. Simplified: imRoundPixel (0x446230) also diffuses the
 * rounding error from channel to channel; the game uses this only for flat fills (black / white textures). */
unsigned csiHeaderMakePixelDWord(const csiHEADER *h, const imPIXEL *px)
{
    unsigned v = 0, i;
    for (i = 0; i < h->channels && i < 8; i++) {
        int bits = rangeBits(h->ranges[i]);
        float f;
        unsigned q, max;
        switch (h->names[i]) {
        case 'A': f = px->a; break;
        case 'R': f = px->r; break;
        case 'G': f = px->g; break;
        case 'B': f = px->b; break;
        case 'I': f = px->r; break;
        default: continue;
        }
        if (!bits)
            continue;
        if (!(f >= 0.0f))
            f = 0.0f;
        if (f > 0.999999f)
            f = 0.999999f;
        max = 1u << bits;
        q = (unsigned)(__int64)((double)max * f);
        if (q >= max)
            q = max - 1;
        v |= q << rangeLow(h->ranges[i]);
    }
    return v;
}

/* @ 0x442390 */
void csiFillRect(csiPICTURE *p, int mip, int x, int y, int w, int h, const imPIXEL *px)
{
    unsigned v = csiHeaderMakePixelDWord(&p->h, px);
    int r, c;
    for (r = y; r < y + h; r++)
        for (c = x; c < x + w; c++) {
            unsigned char *d = p->mip[mip] + (c + (unsigned)(r * (int)p->h.width) / (1u << mip)) * p->h.bpp;
            switch (p->h.bpp) {
            case 4: d[3] = (unsigned char)(v >> 24);    /* fall through */
            case 3: d[2] = (unsigned char)(v >> 16);    /* fall through */
            case 2: d[1] = (unsigned char)(v >> 8);     /* fall through */
            case 1: d[0] = (unsigned char)v;
            }
        }
}

/* @ 0x442470 */
void csiFill(csiPICTURE *p, int mip, const imPIXEL *px)
{
    csiFillRect(p, mip, 0, 0, (int)p->h.width, (int)p->h.height, px);
}

static unsigned readPacked(const unsigned char *s, unsigned bpp)
{
    unsigned v = 0;
    switch (bpp) {
    case 4: v = (unsigned)s[3] << 24;   /* fall through */
    case 3: v |= (unsigned)s[2] << 16;  /* fall through */
    case 2: v |= (unsigned)s[1] << 8;   /* fall through */
    case 1: v |= s[0];
    }
    return v;
}

/* @ 0x444230  a pixel as 0..1 floats; 'I' sets r, g and b */
void csiGetImPixel(const csiPICTURE *p, int x, int y, int mip, imPIXEL *px)
{
    unsigned div, i;
    const unsigned char *s;
    unsigned raw;
    if (!px || !p || (unsigned)mip >= p->h.mips)
        return;
    div = 1u << mip;
    if (x >= (int)(p->h.width / div) || y >= (int)(p->h.height / div))
        return;
    memset(px, 0, sizeof(*px));
    s = p->mip[mip] + ((unsigned)(p->h.width * y) / div + x) * p->h.bpp;
    raw = readPacked(s, p->h.bpp);
    for (i = 0; i < p->h.channels && i < 8; i++) {
        int bits = rangeBits(p->h.ranges[i]), low = rangeLow(p->h.ranges[i]);
        unsigned mask = bits >= 32 ? 0xffffffffu : ((1u << bits) - 1) << low;
        float f = (float)((raw & mask) >> low) / (float)((1 << bits) - 1);
        switch (p->h.names[i]) {
        case 'A': px->a = f; break;
        case 'B': px->b = f; break;
        case 'G': px->g = f; break;
        case 'I': px->r = px->g = px->b = f; break;
        case 'R': px->r = f; break;
        }
    }
}

/* @ 0x4452c0 */
static int headerValid(const csiHEADER *h)
{
    return h->magic == CSI_MAGIC && h->headerSize == 0xa0 && h->dataOffset >= 0xa0 && h->width && h->height &&
           h->bpp && h->mips && h->mips < 0xb;
}

/* a picture from a CSI file's bytes (the reading part of 0x444c50; the database embeds CSI files) */
csiPICTURE *csiLoadPictureMem(const unsigned char *buf, unsigned size)
{
    unsigned pos, need, i;
    csiPICTURE *p;
    if (size < sizeof(csiHEADER) || !headerValid((const csiHEADER *)buf)) {
        g_csiError = 4;
        return NULL;
    }
    p = (csiPICTURE *)memCalloc(1, sizeof(csiPICTURE));
    if (!p) {
        g_csiError = 2;
        return NULL;
    }
    memcpy(&p->h, buf, sizeof(csiHEADER));
    pos = 0xa0;
    p->paletteSize = p->h.dataOffset - p->h.headerSize;
    if (p->paletteSize) {
        p->palette = (unsigned char *)memCalloc(1, p->paletteSize);
        if (!p->palette || pos + p->paletteSize > size)
            goto fail;
        memcpy(p->palette, buf + pos, p->paletteSize);
        pos += p->paletteSize;
    }
    need = p->h.height * p->h.width;
    for (i = 0; i < p->h.mips; i++, need >>= 2) {
        unsigned n = need * p->h.bpp;
        p->mip[i] = (unsigned char *)memCalloc(p->h.bpp, need);
        if (!p->mip[i] || pos + n > size)
            goto fail;
        memcpy(p->mip[i], buf + pos, n);
        pos += n;
    }
    g_csiError = 0;
    return p;
fail:
    csiDestroyImage(p);
    g_csiError = 1;
    return NULL;
}

/* @ 0x444c50  error codes in g_csiError like the original: 2 no memory / not found, 4 bad header, 1 read error */
csiPICTURE *csiLoadPicture(const char *path)
{
    unsigned size;
    unsigned char *buf = (unsigned char *)tioLoadFile(path, &size);
    csiPICTURE *p;
    if (!buf) {
        g_csiError = 3;
        return NULL;
    }
    p = csiLoadPictureMem(buf, size);
    memFree(buf);
    return p;
}

/* @ 0x445140 */
int csiLoadHeader(const char *path, csiHEADER *h)
{
    unsigned size;
    unsigned char *buf;
    if (!path) {
        g_csiError = 3;
        return 0;
    }
    if (!h) {
        g_csiError = 6;
        return 0;
    }
    buf = (unsigned char *)tioLoadFile(path, &size);
    if (!buf) {
        g_csiError = 3;
        return 0;
    }
    if (size < sizeof(csiHEADER) || !headerValid((const csiHEADER *)buf)) {
        memFree(buf);
        g_csiError = 4;
        return 0;
    }
    memcpy(h, buf, sizeof(*h));
    memFree(buf);
    g_csiError = 0;
    return 1;
}

/* new: one mip level as B, G, R, A bytes (stands in for csiPicture2Buffer 0x4428e0 with the D3D8 driver's
 * formats); I channels go to r, g, b; formats without alpha are opaque */
int csiToBGRA(const csiPICTURE *p, int mip, unsigned char *out, int pitch)
{
    unsigned w, h, x, y, i;
    int hasAlpha = 0;
    if (!p || (unsigned)mip >= p->h.mips)
        return 0;
    w = p->h.width >> mip;
    h = p->h.height >> mip;
    if (!w)
        w = 1;
    if (!h)
        h = 1;
    for (i = 0; i < p->h.channels && i < 8; i++)
        if (p->h.names[i] == 'A')
            hasAlpha = 1;
    if (csiHeaderCheckFormat(&p->h) == CSI_ARGB8888) {     /* already B, G, R, A bytes (the same result, faster:
                                                             * the large mod textures, modimg.c) */
        for (y = 0; y < h; y++)
            memcpy(out + (size_t)y * pitch, p->mip[mip] + (size_t)y * w * 4, (size_t)w * 4);
        return 1;
    }
    for (y = 0; y < h; y++) {
        unsigned char *d = out + (size_t)y * pitch;
        const unsigned char *s = p->mip[mip] + (size_t)y * w * p->h.bpp;
        for (x = 0; x < w; x++, s += p->h.bpp, d += 4) {
            unsigned raw = readPacked(s, p->h.bpp);
            unsigned char c[4] = {0, 0, 0, 255};   /* b, g, r, a */
            for (i = 0; i < p->h.channels && i < 8; i++) {
                int bits = rangeBits(p->h.ranges[i]), low = rangeLow(p->h.ranges[i]);
                unsigned v, max;
                if (!bits)
                    continue;
                max = (1u << bits) - 1;
                v = (raw >> low) & max;
                v = (v * 255 + max / 2) / max;
                switch (p->h.names[i]) {
                case 'B': c[0] = (unsigned char)v; break;
                case 'G': c[1] = (unsigned char)v; break;
                case 'R': c[2] = (unsigned char)v; break;
                case 'A': c[3] = (unsigned char)v; break;
                case 'I': c[0] = c[1] = c[2] = (unsigned char)v; break;
                }
            }
            if (!hasAlpha)
                c[3] = 255;
            d[0] = c[0];
            d[1] = c[1];
            d[2] = c[2];
            d[3] = c[3];
        }
    }
    return 1;
}
