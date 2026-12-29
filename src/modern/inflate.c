/* Raw DEFLATE decoder (RFC 1951: stored, fixed and dynamic Huffman blocks) and CRC-32, written for the mods' .zip
 * files (modfs.c). Not in the original game. Canonical Huffman codes are decoded the simple way (a count of
 * codes per length and the symbols in code order, one bit at a time), which is plenty for mod files. */
#include <string.h>
#include "inflate.h"

#define MAXBITS 15
#define MAXLCODES 286
#define MAXDCODES 30
#define FIXLCODES 288               /* the fixed code has 288 literal / length codes (286, 287 never used, but they
                                     * take their place in the canonical code: without them every 9-bit literal
                                     * 144 .. 255 came out 4 too high; fixed 2026-11-15) */

typedef struct INFSTATE {
    const unsigned char *in;
    size_t inLen, inPos;
    unsigned char *out;
    size_t outLen, outPos;
    unsigned bitBuf;
    int bitCnt;
    int bad;
} INFSTATE;

typedef struct HUFF {
    short count[MAXBITS + 1];       /* codes of each length */
    short symbol[FIXLCODES];        /* the symbols, ordered by code */
} HUFF;

static int bits(INFSTATE *s, int need)
{
    unsigned v = s->bitBuf;
    while (s->bitCnt < need) {
        if (s->inPos >= s->inLen) {
            s->bad = 1;
            return 0;
        }
        v |= (unsigned)s->in[s->inPos++] << s->bitCnt;
        s->bitCnt += 8;
    }
    s->bitBuf = v >> need;
    s->bitCnt -= need;
    return (int)(v & ((1u << need) - 1));
}

static int stored(INFSTATE *s)
{
    unsigned len;
    s->bitBuf = 0;
    s->bitCnt = 0;
    if (s->inPos + 4 > s->inLen)
        return 0;
    len = s->in[s->inPos] | s->in[s->inPos + 1] << 8;
    if ((s->in[s->inPos + 2] | s->in[s->inPos + 3] << 8) != (~len & 0xffff))
        return 0;
    s->inPos += 4;
    if (s->outPos + len > s->outLen) {  /* (2026-12-04: a head read, modfs.c readHead: what fits is still given -
                                         * a zip's PNG is often a stored block longer than the head) */
        size_t fit = s->outLen - s->outPos;
        if (s->inPos + fit <= s->inLen) {
            memcpy(s->out + s->outPos, s->in + s->inPos, fit);
            s->outPos += fit;
        }
        return 0;
    }
    if (s->inPos + len > s->inLen)
        return 0;
    memcpy(s->out + s->outPos, s->in + s->inPos, len);
    s->inPos += len;
    s->outPos += len;
    return 1;
}

static int decode(INFSTATE *s, const HUFF *h)
{
    int code = 0, first = 0, index = 0, len, count;
    for (len = 1; len <= MAXBITS; len++) {
        code |= bits(s, 1);
        if (s->bad)
            return -1;
        count = h->count[len];
        if (code - count < first)
            return h->symbol[index + (code - first)];
        index += count;
        first += count;
        first <<= 1;
        code <<= 1;
    }
    return -1;
}

/* 0: complete, > 0: incomplete (allowed for single-code distance sets), < 0: over-subscribed */
static int construct(HUFF *h, const short *length, int n)
{
    short offs[MAXBITS + 1];
    int sym, len, left;
    for (len = 0; len <= MAXBITS; len++)
        h->count[len] = 0;
    for (sym = 0; sym < n; sym++)
        h->count[length[sym]]++;
    if (h->count[0] == n)
        return 0;
    left = 1;
    for (len = 1; len <= MAXBITS; len++) {
        left <<= 1;
        left -= h->count[len];
        if (left < 0)
            return left;
    }
    offs[1] = 0;
    for (len = 1; len < MAXBITS; len++)
        offs[len + 1] = (short)(offs[len] + h->count[len]);
    for (sym = 0; sym < n; sym++)
        if (length[sym])
            h->symbol[offs[length[sym]]++] = (short)sym;
    return left;
}

static const short s_lbase[29] = {3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99,
                                  115, 131, 163, 195, 227, 258};
static const short s_lext[29] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0};
static const short s_dbase[30] = {1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025,
                                  1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577};
static const short s_dext[30] = {0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11,
                                 12, 12, 13, 13};

static int codes(INFSTATE *s, const HUFF *lc, const HUFF *dc)
{
    int sym, len;
    size_t dist;
    for (;;) {
        sym = decode(s, lc);
        if (sym < 0)
            return 0;
        if (sym < 256) {
            if (s->outPos >= s->outLen)
                return 0;
            s->out[s->outPos++] = (unsigned char)sym;
        } else if (sym == 256) {
            return 1;
        } else {
            sym -= 257;
            if (sym >= 29)
                return 0;
            len = s_lbase[sym] + bits(s, s_lext[sym]);
            sym = decode(s, dc);
            if (sym < 0 || sym >= 30 || s->bad)
                return 0;
            dist = (size_t)(s_dbase[sym] + bits(s, s_dext[sym]));
            if (s->bad || dist > s->outPos)
                return 0;
            if (s->outPos + (size_t)len > s->outLen) {  /* (a head read: the part that fits) */
                while (s->outPos < s->outLen) {
                    s->out[s->outPos] = s->out[s->outPos - dist];
                    s->outPos++;
                }
                return 0;
            }
            while (len--) {
                s->out[s->outPos] = s->out[s->outPos - dist];
                s->outPos++;
            }
        }
    }
}

static HUFF s_fixLc, s_fixDc;       /* the fixed codes (built once: infInit, else the first fixed block) */
static int s_fixBuilt;

static void buildFixed(void)
{
    HUFF *lc = &s_fixLc, *dc = &s_fixDc;
    if (!s_fixBuilt) {
        short len[FIXLCODES];
        int i;
        for (i = 0; i < 144; i++)
            len[i] = 8;
        for (; i < 256; i++)
            len[i] = 9;
        for (; i < 280; i++)
            len[i] = 7;
        for (; i < FIXLCODES; i++)
            len[i] = 8;
        construct(lc, len, FIXLCODES);
        for (i = 0; i < MAXDCODES; i++)
            len[i] = 5;
        construct(dc, len, MAXDCODES);
        s_fixBuilt = 1;
    }
}

static int fixedBlock(INFSTATE *s)
{
    buildFixed();
    return codes(s, &s_fixLc, &s_fixDc);
}

static int dynamicBlock(INFSTATE *s)
{
    static const short order[19] = {16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15};
    short lengths[MAXLCODES + MAXDCODES];
    HUFF lc, dc;
    int nlen, ndist, ncode, index, err;
    nlen = bits(s, 5) + 257;
    ndist = bits(s, 5) + 1;
    ncode = bits(s, 4) + 4;
    if (s->bad || nlen > MAXLCODES || ndist > MAXDCODES)
        return 0;
    for (index = 0; index < ncode; index++)
        lengths[order[index]] = (short)bits(s, 3);
    for (; index < 19; index++)
        lengths[order[index]] = 0;
    if (s->bad || construct(&lc, lengths, 19) != 0)
        return 0;
    index = 0;
    while (index < nlen + ndist) {
        int sym = decode(s, &lc), len = 0, rep;
        if (sym < 0)
            return 0;
        if (sym < 16) {
            lengths[index++] = (short)sym;
            continue;
        }
        if (sym == 16) {
            if (index == 0)
                return 0;
            len = lengths[index - 1];
            rep = 3 + bits(s, 2);
        } else if (sym == 17)
            rep = 3 + bits(s, 3);
        else
            rep = 11 + bits(s, 7);
        if (s->bad || index + rep > nlen + ndist)
            return 0;
        while (rep--)
            lengths[index++] = (short)len;
    }
    if (lengths[256] == 0)
        return 0;
    err = construct(&lc, lengths, nlen);
    if (err < 0 || (err > 0 && nlen - lc.count[0] != 1))
        return 0;
    err = construct(&dc, lengths + nlen, ndist);
    if (err < 0 || (err > 0 && ndist - dc.count[0] != 1))
        return 0;
    return codes(s, &lc, &dc);
}

int infRaw(const unsigned char *src, size_t srcLen, unsigned char *dst, size_t dstLen, size_t *outLen)
{
    INFSTATE s;
    int last, type, ok;
    memset(&s, 0, sizeof(s));
    s.in = src;
    s.inLen = srcLen;
    s.out = dst;
    s.outLen = dstLen;
    do {
        last = bits(&s, 1);
        type = bits(&s, 2);
        if (s.bad)
            break;
        ok = type == 0 ? stored(&s) : type == 1 ? fixedBlock(&s) : type == 2 ? dynamicBlock(&s) : 0;
        if (!ok || s.bad) {
            s.bad = 1;
            break;
        }
    } while (!last);
    if (outLen)
        *outLen = s.outPos;
    return !s.bad;
}

static unsigned s_crcTable[256];
static int s_crcBuilt;

static void buildCrc(void)
{
    unsigned i, k, c;
    if (s_crcBuilt)
        return;
    for (i = 0; i < 256; i++) {
        for (c = i, k = 0; k < 8; k++)
            c = c & 1 ? 0xedb88320u ^ (c >> 1) : c >> 1;
        s_crcTable[i] = c;
    }
    s_crcBuilt = 1;
}

unsigned infCrc32(unsigned crc, const void *data, size_t len)
{
    const unsigned char *p = (const unsigned char *)data;
    buildCrc();
    crc = ~crc;
    while (len--)
        crc = s_crcTable[(crc ^ *p++) & 0xff] ^ (crc >> 8);
    return ~crc;
}

/* (2026-12-03) both tables built now: the texture decoding threads (src\modern\texpar.c) then only read them */
void infInit(void)
{
    buildFixed();
    buildCrc();
}
