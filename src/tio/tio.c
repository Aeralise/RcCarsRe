/* tio, the engine's typed I/O (RCCARS.exe 0x417e90 - 0x422070): handles ('TXIO') over a C stream (type 1), a
 * Win32 file handle (type 2) or memory (type 3), each with a table of 25 read / write procedures chosen by the
 * handle's byte order (flag 0x8000: "HF", high byte first). The binary chunk streams of the databases and saves
 * (tiohbReadChunk: u16 tag, u32 absolute end offset, a u32 extra with tag bit 0x400 or kind 9) are read through
 * them. One handle is current (tioSetHandle); the default handle (0x70d638) also carries the error / warning
 * callbacks. Rebuilt here: the handles, the C-stream and memory procedures, opening files (packs first when
 * reading, 0x41e0a0) and memory, the tiohb wrappers and chunk readers, messages. The text parser (tioh* reading,
 * preprocessor, variables, expressions; registered by tioInit) is not rebuilt: src\core\ini.c and
 * src\game\glex.c read the scripts' text themselves. */
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <io.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"
#include "modfs.h"

#define TIO_MAX_HANDLES 100

static TIOHANDLE *s_handles[TIO_MAX_HANDLES];  /* 0x70c9c8 */
static int s_initCount;                         /* 0x70d630 */
static char *s_lastError;                       /* 0x70d634 tioLastError, 0x400 bytes */
static TIOHANDLE *s_default;                    /* 0x70d638 */
static TIOHANDLE *s_cur;                        /* 0x70d644 */
static char s_message[0x400];                   /* 0x70d64c */
int g_tioError;                                 /* 0x57dcc0 the last open error: 1 memory, 2 open, 3 access, 5 args */
static int (*s_strcmp)(const char *, const char *) = _stricmp;   /* 0x55efa0 */

static TIOHANDLE *cur(TIOHANDLE *h)
{
    return h ? h : s_cur;
}

/* ---- the procedures of no stream (type 0) ---- */

static int __cdecl nullProc(void)              /* 0x... a "return 0" shared by the empty slots */
{
    return 0;
}

static void setNullRead(TIOHANDLE *h)          /* 0x41d2e0 */
{
    int i;
    for (i = TIOP_READBYTE; i <= TIOP_READ; i++)
        h->proc[i] = (TIOPROC)nullProc;
}

static void setNullWrite(TIOHANDLE *h)         /* 0x41d330 */
{
    int i;
    for (i = TIOP_WRITEBYTE; i <= TIOP_WRITE; i++)
        h->proc[i] = (TIOPROC)nullProc;
}

static void swap2(unsigned char *p, int n)      /* 0x422030 */
{
    for (; n > 0; n--, p += 2) {
        unsigned char t = p[0];
        p[0] = p[1];
        p[1] = t;
    }
}

static void swap4(unsigned char *p, int n)      /* 0x422050 */
{
    for (; n > 0; n--, p += 4) {
        unsigned char t = p[0];
        p[0] = p[3];
        p[3] = t;
        t = p[1];
        p[1] = p[2];
        p[2] = t;
    }
}

static void saveError(void)
{
    tioError("Error saving data to file (disk full?), errno %i", errno);
}

/* ---- C stream (type 1, 0x418c50 - 0x419470) ---- */

static int fReadByte(TIOHANDLE *h)              /* 0x418c50 */
{
    h->pos++;
    return fgetc(h->file);
}

static unsigned fReadWord(TIOHANDLE *h)         /* 0x418c80 */
{
    unsigned short v = 0;
    h->pos += 2;
    fread(&v, 2, 1, h->file);
    return v;
}

static unsigned fReadWordHF(TIOHANDLE *h)       /* 0x418cc0 */
{
    unsigned short v = 0;
    h->pos += 2;
    fread(&v, 2, 1, h->file);
    return (unsigned)((v & 0xff) << 8 | v >> 8);
}

static unsigned fReadDWord(TIOHANDLE *h)        /* 0x418d00 */
{
    unsigned v = 0;
    h->pos += 4;
    fread(&v, 4, 1, h->file);
    return v;
}

static unsigned fReadDWordHF(TIOHANDLE *h)      /* 0x418d30 (reads through the current handle, as the original) */
{
    unsigned hi = fReadWordHF(s_cur), lo = fReadWordHF(s_cur);
    (void)h;
    return hi << 16 | (lo & 0xffff);
}

static int fReadString(TIOHANDLE *h, char *buf, int size)   /* 0x418d60 */
{
    int n = 0, c;
    if (h->eol == '\n') {
        if (!fgets(buf, size, h->file)) {
            *buf = 0;
            return 0;
        }
        if (h->flags & TIOF_KEEPPOS)
            h->pos = ftell(h->file);
        return (int)strlen(buf) + 1;
    }
    while (n < size - 1) {
        c = fReadByte(h);
        if (c == -1)
            break;
        buf[n] = (char)c;
        if ((char)c == h->eol)
            break;
        n++;
    }
    buf[n + 1] = 0;
    return n;
}

static float fReadFloatHF(TIOHANDLE *h)         /* 0x418f00 */
{
    unsigned char b[4];
    float f;
    b[3] = (unsigned char)fReadByte(h);
    b[2] = (unsigned char)fReadByte(h);
    b[1] = (unsigned char)fReadByte(h);
    b[0] = (unsigned char)fReadByte(h);
    memcpy(&f, b, 4);
    return f;
}

static float fReadFloat(TIOHANDLE *h)           /* 0x418ed0 */
{
    float f = 0.0f;
    h->pos += 4;
    fread(&f, 4, 1, h->file);
    return f;
}

static int fReadPoint2(TIOHANDLE *h, float *p)  /* 0x418e00 */
{
    if (h->flags & TIOF_HF) {
        p[0] = fReadFloatHF(h);
        p[1] = fReadFloatHF(h);
        return 8;
    }
    h->pos += 8;
    fread(p, 4, 2, h->file);
    return 8;
}

static int fReadPoint3(TIOHANDLE *h, float *p)  /* 0x418e60 */
{
    if (h->flags & TIOF_HF) {
        p[0] = fReadFloatHF(h);
        p[1] = fReadFloatHF(h);
        p[2] = fReadFloatHF(h);
        return 12;
    }
    h->pos += 12;
    fread(p, 4, 3, h->file);
    return 12;
}

static int fRead(TIOHANDLE *h, void *buf, int size, int count)  /* 0x418f40 */
{
    int n;
    if (size * count == 0)
        return 0;
    n = (int)fread(buf, (size_t)size, (size_t)count, h->file);
    h->pos += n * size;
    if (h->flags & TIOF_HF) {
        if (size == 2)
            swap2((unsigned char *)buf, count);
        else if (size == 4)
            swap4((unsigned char *)buf, count);
    }
    return n;
}

static int fWriteByte(TIOHANDLE *h, int c)      /* 0x418fc0 */
{
    h->pos++;
    fputc((unsigned char)c, h->file);
    return 1;
}

static int fWriteWord(TIOHANDLE *h, unsigned v) /* 0x419000 */
{
    unsigned short w = (unsigned short)v;
    h->pos += 2;
    if (fwrite(&w, 2, 1, h->file) != 1)
        saveError();
    return 2;
}

static int fWriteWordHF(TIOHANDLE *h, unsigned v)   /* 0x419050 */
{
    unsigned short w = (unsigned short)((v & 0xff) << 8 | (v >> 8 & 0xff));
    h->pos += 2;
    if (fwrite(&w, 2, 1, h->file) != 1)
        saveError();
    return 2;
}

static int fWriteDWord(TIOHANDLE *h, unsigned v)    /* 0x419280 */
{
    h->pos += 4;
    if (fwrite(&v, 4, 1, h->file) != 1)
        saveError();
    return 4;
}

static int fWriteDWordHF(TIOHANDLE *h, unsigned v)  /* 0x4190b0 */
{
    fWriteWordHF(h, v >> 16);
    fWriteWordHF(h, v & 0xffff);
    return 4;
}

static int fWriteString(TIOHANDLE *h, const char *s)   /* 0x4190e0: like the memory one (0x41a1f0) */
{
    const char *e = h->eol ? strchr(s, h->eol) : NULL;
    size_t n = e ? (size_t)(e - s) + 1 : strlen(s) + 1;
    h->pos += (int)n;
    if (fwrite(s, 1, n, h->file) != n)
        saveError();
    return (int)n;
}

static int fWriteFloatHF(TIOHANDLE *h, unsigned v)  /* 0x4192d0 */
{
    fWriteByte(h, (int)(v >> 24));
    fWriteByte(h, (int)(v >> 16));
    fWriteByte(h, (int)(v >> 8));
    fWriteByte(h, (int)v);
    return 4;
}

static int fWritePoint2(TIOHANDLE *h, const unsigned *p)   /* 0x419170 */
{
    if (h->flags & TIOF_HF) {
        fWriteFloatHF(h, p[0]);
        fWriteFloatHF(h, p[1]);
        return 8;
    }
    h->pos += 8;
    if (fwrite(p, 4, 2, h->file) < 2)
        saveError();
    return 8;
}

static int fWritePoint3(TIOHANDLE *h, const unsigned *p)   /* 0x4191f0 */
{
    if (h->flags & TIOF_HF) {
        fWriteFloatHF(h, p[0]);
        fWriteFloatHF(h, p[1]);
        fWriteFloatHF(h, p[2]);
        return 12;
    }
    h->pos += 12;
    if (fwrite(p, 4, 3, h->file) < 3)
        saveError();
    return 12;
}

static int fWrite(TIOHANDLE *h, void *buf, int size, int count)    /* 0x419310 (the data is swapped back after) */
{
    int n;
    if (size * count == 0)
        return 0;
    if (h->flags & TIOF_HF) {
        if (size == 2)
            swap2((unsigned char *)buf, count);
        else if (size == 4)
            swap4((unsigned char *)buf, count);
    }
    n = (int)fwrite(buf, (size_t)size, (size_t)count, h->file);
    if (n < count)
        saveError();
    h->pos += n * size;
    if (h->flags & TIOF_HF) {
        if (size == 2)
            swap2((unsigned char *)buf, count);
        else if (size == 4)
            swap4((unsigned char *)buf, count);
    }
    return n;
}

static int fTell(TIOHANDLE *h)                  /* 0x4193e0 */
{
    return h->pos;
}

static int fSeek(TIOHANDLE *h, int offset, int whence)  /* 0x419410 */
{
    fseek(h->file, offset, whence);
    if (whence == SEEK_SET) {
        h->pos = offset;
        return offset;
    }
    if (whence > 0 && whence < 3) {
        h->pos = ftell(h->file);
        return h->pos;
    }
    return -1;
}

static int fEof(TIOHANDLE *h)                   /* 0x419470 */
{
    return feof(h->file);
}

/* ---- memory (type 3, 0x419c60 - 0x41a670) ---- */

static int mGrow(TIOHANDLE *h, int n)           /* 0x41a670 */
{
    unsigned char *d = h->mem;
    if (h->capacity <= (unsigned)(h->pos + n)) {
        unsigned add = h->capacity / 10;
        if (add < 0x80190)
            add = 0x80190;
        h->capacity += add + (unsigned)n;
        d = (unsigned char *)memRealloc(d, h->capacity);
        if (!d) {
            tioError("Not enough memory to store data");
            h->capacity = 0;
            h->size = 0;
            return 0;
        }
    }
    if ((unsigned)(h->pos + n) > h->size)
        h->size = (unsigned)(h->pos + n);
    h->mem = d;
    return 1;
}

static int mReadByte(TIOHANDLE *h)              /* 0x419c60 (reads one byte past the end, as the original) */
{
    if ((unsigned)h->pos <= h->size)
        return (signed char)h->mem[h->pos++];
    return -1;
}

static unsigned mReadWord(TIOHANDLE *h)         /* 0x419c90 */
{
    unsigned short v;
    if ((unsigned)h->pos + 1 > h->size)
        return 0xffffffffu;
    memcpy(&v, h->mem + h->pos, 2);
    h->pos += 2;
    return v;
}

static unsigned mReadDWord(TIOHANDLE *h)        /* 0x419cd0 */
{
    unsigned v;
    if ((unsigned)h->pos + 3 > h->size)
        return 0xffffffffu;
    memcpy(&v, h->mem + h->pos, 4);
    h->pos += 4;
    return v;
}

static unsigned mReadWordHF(TIOHANDLE *h)       /* 0x419d10 */
{
    unsigned v;
    if ((unsigned)h->pos + 1 >= h->size)
        return 0xffffffffu;
    v = (unsigned)h->mem[h->pos] << 8 | h->mem[h->pos + 1];
    h->pos += 2;
    return v;
}

static unsigned mReadDWordHF(TIOHANDLE *h)      /* 0x419d60 */
{
    unsigned hi = mReadWordHF(h), lo = mReadWordHF(h);
    return (hi & 0xffff) << 16 | (lo & 0xffff);
}

static int mReadString(TIOHANDLE *h, char *buf, int size)   /* 0x419d90 */
{
    int n = 0;
    while (n < size - 1) {
        if ((unsigned)h->pos >= h->size)
            break;
        buf[n] = (char)h->mem[h->pos++];
        if (buf[n] == h->eol) {
            n++;
            break;
        }
        n++;
    }
    buf[n] = 0;
    return n;
}

static float mReadFloat(TIOHANDLE *h)           /* 0x419f40 */
{
    unsigned v = mReadDWord(h);
    float f;
    memcpy(&f, &v, 4);
    return f;
}

static float mReadFloatHF(TIOHANDLE *h)         /* 0x419f80 */
{
    unsigned char b[4];
    float f;
    b[3] = (unsigned char)mReadByte(h);
    b[2] = (unsigned char)mReadByte(h);
    b[1] = (unsigned char)mReadByte(h);
    b[0] = (unsigned char)mReadByte(h);
    memcpy(&f, b, 4);
    return f;
}

static int mReadPoints(TIOHANDLE *h, float *p, int n)   /* 0x419e00 / 0x419e90 */
{
    int i;
    if (h->flags & TIOF_HF) {
        for (i = 0; i < n; i++)
            p[i] = mReadFloatHF(h);
        return n * 4;
    }
    if ((unsigned)h->pos + (unsigned)n * 4 <= h->size) {
        memcpy(p, h->mem + h->pos, (size_t)n * 4);
        h->pos += n * 4;
        return n * 4;
    }
    h->pos = (int)h->size;
    return 0;
}

static int mReadPoint2(TIOHANDLE *h, float *p)
{
    return mReadPoints(h, p, 2);
}

static int mReadPoint3(TIOHANDLE *h, float *p)
{
    return mReadPoints(h, p, 3);
}

static int mRead(TIOHANDLE *h, void *buf, int size, int count)  /* 0x419fc0 */
{
    unsigned n = (unsigned)(size * count);
    if (!n)
        return 0;
    if (h->size < (unsigned)h->pos + n)
        n = h->size - (unsigned)h->pos;
    memcpy(buf, h->mem + h->pos, n);
    h->pos += (int)n;
    if (h->flags & TIOF_HF) {
        if (size == 2) {
            swap2((unsigned char *)buf, count);
            return (int)n / 2;
        }
        if (size == 4)
            swap4((unsigned char *)buf, count);
    }
    return (int)n / size;
}

static int mWriteByte(TIOHANDLE *h, int c)      /* 0x41a070 */
{
    if (!mGrow(h, 1))
        return 0;
    h->mem[h->pos++] = (unsigned char)c;
    return 1;
}

static int mWriteWord(TIOHANDLE *h, unsigned v) /* 0x41a0b0 */
{
    unsigned short w = (unsigned short)v;
    if (!mGrow(h, 2))
        return 0;
    memcpy(h->mem + h->pos, &w, 2);
    h->pos += 2;
    return 2;
}

static int mWriteWordHF(TIOHANDLE *h, unsigned v)   /* 0x41a140 */
{
    if (!mGrow(h, 2))
        return 0;
    h->mem[h->pos++] = (unsigned char)(v >> 8);
    h->mem[h->pos++] = (unsigned char)v;
    return 2;
}

static int mWriteDWord(TIOHANDLE *h, unsigned v)    /* 0x41a100 */
{
    if (!mGrow(h, 4))
        return 0;
    memcpy(h->mem + h->pos, &v, 4);
    h->pos += 4;
    return 4;
}

/* @ 0x41a3d0  the memory stream's float: stored through the x87 (fld / fstp), which turns a signalling NaN into a
 * quiet one (bit 22 set); every other value is kept. (The file stream's float 0x419280 fwrites the bits as they
 * are.) Found by harness\plrtest.c. */
static int mWriteFloat(TIOHANDLE *h, unsigned v)
{
    if ((v & 0x7f800000u) == 0x7f800000u && (v & 0x7fffffu) && !(v & 0x400000u))
        v |= 0x400000u;
    return mWriteDWord(h, v);
}

static int mWriteDWordHF(TIOHANDLE *h, unsigned v)  /* 0x41a1a0 */
{
    mWriteWordHF(h, v >> 16);
    mWriteWordHF(h, v & 0xffff);
    return 4;
}

static int mWriteFloatHF(TIOHANDLE *h, unsigned v)  /* 0x41a410 */
{
    mWriteByte(h, (int)(v >> 24));
    mWriteByte(h, (int)(v >> 16));
    mWriteByte(h, (int)(v >> 8));
    mWriteByte(h, (int)v);
    return 4;
}

static int mWriteString(TIOHANDLE *h, const char *s)   /* 0x41a1f0: up to and with the end-of-line character, or
                                                         * the whole string with its zero */
{
    size_t n;
    const char *e = h->eol ? strchr(s, h->eol) : NULL;
    n = e ? (size_t)(e - s) + 1 : strlen(s) + 1;
    if (!mGrow(h, (int)n))
        return 0;
    memcpy(h->mem + h->pos, s, n);
    h->pos += (int)n;
    return (int)n;
}

static int mWritePoints(TIOHANDLE *h, const unsigned *p, int n)    /* 0x41a290 / 0x41a320 */
{
    int i;
    if (h->flags & TIOF_HF) {
        for (i = 0; i < n; i++)
            mWriteFloatHF(h, p[i]);
        return n * 4;
    }
    if (!mGrow(h, n * 4))
        return 0;
    memcpy(h->mem + h->pos, p, (size_t)n * 4);
    h->pos += n * 4;
    return n * 4;
}

static int mWritePoint2(TIOHANDLE *h, const unsigned *p)
{
    return mWritePoints(h, p, 2);
}

static int mWritePoint3(TIOHANDLE *h, const unsigned *p)
{
    return mWritePoints(h, p, 3);
}

static int mWrite(TIOHANDLE *h, void *buf, int size, int count)    /* 0x41a450 */
{
    int n = size * count;
    if (!n || !mGrow(h, n))
        return 0;
    memcpy(h->mem + h->pos, buf, (size_t)n);
    if (h->flags & TIOF_HF) {
        if (size == 2)
            swap2(h->mem + h->pos, count);
        else if (size == 4)
            swap4(h->mem + h->pos, count);
    }
    h->pos += n;
    return n;
}

static int mTell(TIOHANDLE *h)                  /* 0x41a500 */
{
    return h->pos;
}

static int mSeek(TIOHANDLE *h, int offset, int whence)  /* 0x41a510 (SEEK_END counts back from the end) */
{
    int p;
    switch (whence) {
    case SEEK_SET:
        p = offset;
        break;
    case SEEK_CUR:
        p = h->pos + offset;
        break;
    case SEEK_END:
        p = (int)h->size - offset;
        break;
    default:
        return -1;
    }
    if (p < 0)
        p = 0;
    if ((unsigned)p > h->size)
        p = (int)h->size;
    h->pos = p;
    return p;
}

static int mEof(TIOHANDLE *h)                   /* 0x41a560 */
{
    return (unsigned)h->pos >= h->size;
}

/* ---- handles ---- */

#define P(f) ((TIOPROC)(f))

/* @ 0x41cdc0  the procedures of the handle's stream; HF swaps the word / dword / float slots */
static void setProcs(TIOHANDLE *h)
{
    int hf = (h->flags & TIOF_HF) != 0;
    switch (h->type) {
    case 0:
        setNullRead(h);
        setNullWrite(h);
        h->proc[TIOP_TELL] = h->proc[TIOP_SEEK] = h->proc[TIOP_EOF] = P(nullProc);
        break;
    case 1:
        h->proc[TIOP_READBYTE] = P(fReadByte);
        h->proc[hf ? TIOP_READWORDHF : TIOP_READWORD] = P(fReadWord);
        h->proc[hf ? TIOP_READDWORDHF : TIOP_READDWORD] = P(fReadDWord);
        h->proc[hf ? TIOP_READWORD : TIOP_READWORDHF] = P(fReadWordHF);
        h->proc[hf ? TIOP_READDWORD : TIOP_READDWORDHF] = P(fReadDWordHF);
        h->proc[hf ? TIOP_READFLOATHF : TIOP_READFLOAT] = P(fReadFloat);
        h->proc[hf ? TIOP_READFLOAT : TIOP_READFLOATHF] = P(fReadFloatHF);
        h->proc[TIOP_READSTRING] = P(fReadString);
        h->proc[TIOP_READPOINT2] = P(fReadPoint2);
        h->proc[TIOP_READPOINT3] = P(fReadPoint3);
        h->proc[TIOP_READ] = P(fRead);
        h->proc[TIOP_WRITEBYTE] = P(fWriteByte);
        h->proc[hf ? TIOP_WRITEWORDHF : TIOP_WRITEWORD] = P(fWriteWord);
        h->proc[hf ? TIOP_WRITEDWORDHF : TIOP_WRITEDWORD] = P(fWriteDWord);
        h->proc[hf ? TIOP_WRITEWORD : TIOP_WRITEWORDHF] = P(fWriteWordHF);
        h->proc[hf ? TIOP_WRITEDWORD : TIOP_WRITEDWORDHF] = P(fWriteDWordHF);
        h->proc[hf ? TIOP_WRITEFLOATHF : TIOP_WRITEFLOAT] = P(fWriteDWord);
        h->proc[hf ? TIOP_WRITEFLOAT : TIOP_WRITEFLOATHF] = P(fWriteFloatHF);
        h->proc[TIOP_WRITESTRING] = P(fWriteString);
        h->proc[TIOP_WRITEPOINT2] = P(fWritePoint2);
        h->proc[TIOP_WRITEPOINT3] = P(fWritePoint3);
        h->proc[TIOP_WRITE] = P(fWrite);
        h->proc[TIOP_TELL] = P(fTell);
        h->proc[TIOP_SEEK] = P(fSeek);
        h->proc[TIOP_EOF] = P(fEof);
        break;
    case 3:
        h->proc[TIOP_READBYTE] = P(mReadByte);
        h->proc[hf ? TIOP_READWORDHF : TIOP_READWORD] = P(mReadWord);
        h->proc[hf ? TIOP_READDWORDHF : TIOP_READDWORD] = P(mReadDWord);
        h->proc[hf ? TIOP_READWORD : TIOP_READWORDHF] = P(mReadWordHF);
        h->proc[hf ? TIOP_READDWORD : TIOP_READDWORDHF] = P(mReadDWordHF);
        h->proc[hf ? TIOP_READFLOATHF : TIOP_READFLOAT] = P(mReadFloat);
        h->proc[hf ? TIOP_READFLOAT : TIOP_READFLOATHF] = P(mReadFloatHF);
        h->proc[TIOP_READSTRING] = P(mReadString);
        h->proc[TIOP_READPOINT2] = P(mReadPoint2);
        h->proc[TIOP_READPOINT3] = P(mReadPoint3);
        h->proc[TIOP_READ] = P(mRead);
        h->proc[TIOP_WRITEBYTE] = P(mWriteByte);
        h->proc[hf ? TIOP_WRITEWORDHF : TIOP_WRITEWORD] = P(mWriteWord);
        h->proc[hf ? TIOP_WRITEDWORDHF : TIOP_WRITEDWORD] = P(mWriteDWord);
        h->proc[hf ? TIOP_WRITEWORD : TIOP_WRITEWORDHF] = P(mWriteWordHF);
        h->proc[hf ? TIOP_WRITEDWORD : TIOP_WRITEDWORDHF] = P(mWriteDWordHF);
        h->proc[hf ? TIOP_WRITEFLOATHF : TIOP_WRITEFLOAT] = P(mWriteFloat);
        h->proc[hf ? TIOP_WRITEFLOAT : TIOP_WRITEFLOATHF] = P(mWriteFloatHF);
        h->proc[TIOP_WRITESTRING] = P(mWriteString);
        h->proc[TIOP_WRITEPOINT2] = P(mWritePoint2);
        h->proc[TIOP_WRITEPOINT3] = P(mWritePoint3);
        h->proc[TIOP_WRITE] = P(mWrite);
        h->proc[TIOP_TELL] = P(mTell);
        h->proc[TIOP_SEEK] = P(mSeek);
        h->proc[TIOP_EOF] = P(mEof);
        break;
    default:                                    /* type 2 (Win32 handles) is not used by the game's reading */
        return;
    }
    if (!(h->flags & TIOF_UPDATE)) {
        if ((h->flags & 0xff & 1) == 1)         /* read only: no writing */
            setNullWrite(h);
        if ((h->flags & 0xff & 2) == 2)         /* write only: no reading */
            setNullRead(h);
    }
}

/* @ 0x41cd60 / 0x41cd90  the open handles */
static void listAdd(TIOHANDLE *h)
{
    int i;
    for (i = 0; i < TIO_MAX_HANDLES && s_handles[i]; i++)
        ;
    if (i != TIO_MAX_HANDLES)
        s_handles[i] = h;
}

static void listRemove(TIOHANDLE *h)
{
    int i;
    for (i = 0; i < TIO_MAX_HANDLES; i++)
        if (s_handles[i] == h) {
            s_handles[i] = NULL;
            return;
        }
}

/* @ 0x41dab0  a new handle; binary (flags & 4) ones have no text parser state */
static TIOHANDLE *allocHandle(unsigned flags)
{
    TIOHANDLE *h = (TIOHANDLE *)memCalloc(1, sizeof(TIOHANDLE));
    int i;
    if (!h)
        return NULL;
    h->magic = TIO_MAGIC;
    h->eol = (flags & TIOF_BINARY) ? 0 : '\n';
    if (!(flags & TIOF_BINARY))
        h->line = (char *)memCalloc(1, 0x1000);
    for (i = 0; i < 0x40; i++)
        h->chunkStack[i] = -1;
    h->lineNo = 1;
    h->buf1 = (char *)memCalloc(0x400, 1);
    h->buf2 = (char *)memCalloc(0x400, 1);
    if (!h->buf1 || !h->buf2) {
        memFree(h->buf1);
        memFree(h->buf2);
        memFree(h->line);
        memFree(h);
        return NULL;
    }
    return h;
}

/* @ 0x41dbd0 */
static void freeHandle(TIOHANDLE *h)
{
    memFree(h->line);
    memFree(h->buf1);
    memFree(h->buf2);
    memFree(h);
}

static TIOHANDLE *finishHandle(TIOHANDLE *h)
{
    listAdd(h);
    setProcs(h);
    tioSetHandle(h);
    return h;
}

/* @ 0x41cb30  the default handle (no stream) */
static int createDefault(void)
{
    memset(s_handles, 0, sizeof(s_handles));
    s_default = allocHandle(0);
    if (!s_default)
        return 0;
    s_default->magic = TIO_MAGIC;
    s_default->type = 0;
    setProcs(s_default);
    tioSetHandle(s_default);
    return 1;
}

/* @ 0x41f070  (the text parser's types and functions are registered with the scripts) */
int tioInit(void)
{
    if (s_initCount > 0) {
        s_initCount++;
        return 1;
    }
    s_initCount++;
    s_lastError = (char *)memCalloc(1, 0x400);
    if (!s_lastError) {
        logLevel(8, "_tioLastError_ failed\n");
        return 0;
    }
    return createDefault();
}

/* @ 0x41fc70 */
void tioTerm(void)
{
    if (s_initCount > 1) {
        s_initCount--;
        return;
    }
    s_initCount--;
    tioPackFreeRoot(NULL);
    if (s_default)
        freeHandle(s_default);
    s_default = s_cur = NULL;
    memFree(s_lastError);
    s_lastError = NULL;
}

/* @ 0x420010 / 0x420020 */
void tioSetErrorCB(TIOMSGPROC proc)
{
    if (s_default)
        s_default->onError = proc;
}

void tioSetWarningCB(TIOMSGPROC proc)
{
    if (s_default)
        s_default->onWarning = proc;
}

/* @ 0x41cbb0 */
int tioSetHandle(TIOHANDLE *h)
{
    if (!h)
        h = s_default;
    s_cur = h;
    if (!h || h->magic != TIO_MAGIC)
        s_cur = s_default;
    if (h)
        tiohSetCaseSensitive(h, (h->flags >> 29) & 1);
    return 1;
}

/* @ 0x41cbf0  NULL for the default handle */
TIOHANDLE *tioGetHandle(void)
{
    return s_cur != s_default ? s_cur : NULL;
}

/* @ 0x41d980 */
void tiohSetCaseSensitive(TIOHANDLE *h, int on)
{
    if (on) {
        h->textFlags |= 0x20000000;
        s_strcmp = strcmp;
    } else {
        h->textFlags &= ~0x20000000u;
        s_strcmp = _stricmp;
    }
}

/* @ 0x41e0a0  a file of a pack, read into memory (decrypted), as a memory handle */
static TIOHANDLE *openPacked(const char *name, unsigned flags)
{
    TIOPACK *pack = NULL;
    unsigned offset, size, type = 0;
    unsigned char *d;
    TIOHANDLE *h;
    if (!tioPackFindFile(NULL, name, &offset, &size, &pack, &type) || !pack)
        return NULL;
    d = (unsigned char *)memCalloc(1, size + 1);
    if (!d)
        return NULL;
    if (_fseeki64(pack->file, offset, SEEK_SET) || fread(d, 1, size, pack->file) != size) {
        memFree(d);
        return NULL;
    }
    if (type & 0x20)
        tioPackDecrypt(pack, d, (int)size);
    h = allocHandle(flags);
    if (!h) {
        memFree(d);
        return NULL;
    }
    h->type = 3;
    lstrcpynA(h->name, name, sizeof(h->name));
    h->mem = d;
    h->size = size;
    h->flags = flags;
    h->pos = 0;
    return finishHandle(h);
}

/* modern (not in the original): a mod's file (src\modern\modfs.c, converted when the mod has another format) as a
 * memory handle, like a pack's file */
static TIOHANDLE *openModded(const char *name, unsigned flags)
{
    unsigned size = 0;
    unsigned char *d = (unsigned char *)modsLoad(name, &size);
    TIOHANDLE *h;
    if (!d)
        return NULL;
    h = allocHandle(flags);
    if (!h) {
        memFree(d);
        return NULL;
    }
    h->type = 3;
    lstrcpynA(h->name, name, sizeof(h->name));
    h->mem = d;
    h->size = size;
    h->capacity = size;
    h->flags = flags & ~0x80u;          /* never "delete the file when closed" for a name a mod stands in for */
    h->pos = 0;
    g_tioError = 0;
    return finishHandle(h);
}

/* @ 0x41ded0  flag 0x800000: the whole file in memory (written back when closed) */
static TIOHANDLE *openBuffered(const char *name, unsigned flags)
{
    TIOHANDLE *prev = tioGetHandle(), *h, *mh;
    unsigned f = flags & ~TIOF_BUFFERED, size;
    unsigned char *d;
    int err;
    if (!(flags & 1)) {
        mh = tioInitMemory(NULL, 0, f | TIOF_BUFFERED);
        if (!mh)
            return NULL;
    } else {
        h = tioInitFile(name, f);
        if (!h)
            return NULL;
        size = (unsigned)tiohGetFileSize(h);
        d = (unsigned char *)memCalloc(1, size);
        if (!d) {
            tiohTermHandle(h);
            tioSetHandle(prev);
            g_tioError = 1;
            return NULL;
        }
        tiohbRead(h, d, 1, (int)size);
        err = tiohGetErrorState(h);
        tiohTermHandle(h);
        if (err || !(mh = tioInitMemory(d, (int)size, f))) {
            memFree(d);
            tioSetHandle(prev);
            g_tioError = 5;
            return NULL;
        }
        memFree(d);
    }
    tiohChangeFileName(mh, name);
    return mh;
}

/* @ 0x41d380  flags & 0xb: 1 read, 2 write, 8 append; 4 binary, 0x10 write text in binary mode, 0x20 must be
 * writable, 0x40 update ("+"), 0x80 delete the file when closed, 0x8000 high byte first, 0x10000 "b" for text,
 * 0x80000 not from the packs, 0x800000 kept in memory (0x20: fail when the file exists) */
TIOHANDLE *tioInitFile(const char *name, unsigned flags)
{
    char mode[8];
    FILE *f;
    TIOHANDLE *h;
    int n = 0;
    if (!s_lastError || !name || !*name) {
        g_tioError = 5;
        return NULL;
    }
    switch (flags & 0xb) {
    case 1:
        if (flags & TIOF_BINARY)
            flags |= TIOF_KEEPPOS;
        mode[n++] = 'r';
        if (modsOn() && (h = openModded(name, flags & ~TIOF_BUFFERED)) != NULL)  /* modern: a mod's file first */
            return h;
        if (!(flags & TIOF_NOPACK) && (h = openPacked(name, flags & ~TIOF_BUFFERED)) != NULL)
            return h;
        break;
    case 2:
        mode[n++] = (flags & 0x10) ? 'a' : 'w';
        break;
    case 8:
        mode[n++] = 'a';
        flags |= TIOF_BINARY;
        break;
    default:
        g_tioError = 5;
        return NULL;
    }
    if (flags & TIOF_BUFFERED)
        return openBuffered(name, flags);
    if ((flags & 0x20) && _access(name, 0) == 0) {     /* must not exist yet */
        g_tioError = 3;
        return NULL;
    }
    mode[n++] = (flags & TIOF_BINARY) ? 'b' : ((flags & 0x10000) ? 'b' : 't');
    if (flags & TIOF_UPDATE)
        mode[n++] = '+';
    mode[n] = 0;
    f = fopen(name, mode);
    if (!f) {
        g_tioError = 2;
        return NULL;
    }
    h = allocHandle(flags);
    if (!h) {
        fclose(f);
        g_tioError = 1;
        return NULL;
    }
    h->type = 1;
    lstrcpynA(h->name, name, sizeof(h->name));
    h->file = f;
    h->flags = flags;
    h->pos = ftell(f);
    finishHandle(h);
    g_tioError = 0;
    return h;
}

/* @ 0x41d5c0  a copy of size bytes of data (none: an empty buffer to write into) */
TIOHANDLE *tioInitMemory(const void *data, int size, unsigned flags)
{
    unsigned char *d = NULL;
    TIOHANDLE *h;
    if (!s_lastError || ((flags & 0xb) != 1 && (flags & 0xb) != 2))
        return NULL;
    if (size > 0) {
        d = (unsigned char *)memCalloc(1, (size_t)size);
        if (!d)
            return NULL;
        memcpy(d, data, (size_t)size);
    }
    h = allocHandle(flags);
    if (!h) {
        memFree(d);
        return NULL;
    }
    h->type = 3;
    h->name[0] = 0;
    h->mem = d;
    h->size = (unsigned)size;
    h->capacity = (unsigned)size;
    h->flags = flags;
    h->pos = 0;
    return finishHandle(h);
}

/* @ 0x41d770 */
int tiohTermHandle(TIOHANDLE *h)
{
    int ok = 1;
    if (!h)
        return 0;
    if (h->flags & TIOF_BUFFERED) {             /* 0x41e010: the memory written to the file */
        TIOHANDLE *fh;
        unsigned size = (unsigned)tiohGetFileSize(h);
        void *mem = tiohGetMemoryPtr(h);
        int err;
        h->flags &= ~TIOF_BUFFERED;
        fh = tioInitFile(tiohFileName(h), h->flags);
        if (!fh)
            return 0;
        tiohbWrite(fh, mem, 1, (int)size);
        err = tiohGetErrorState(fh);
        ok = tiohTermHandle(fh);
        tioSetHandle(h);
        if (err || !ok)
            return 0;
        return tiohTermHandle(h);
    }
    switch (h->type) {
    case 1:
        if (fclose(h->file)) {
            tioError("Can't close file %s", h->name);
            return 0;
        }
        break;
    case 3:
        memFree(h->mem);
        break;
    default:
        return 0;
    }
    if ((h->flags & 0x80) && h->name[0])
        remove(h->name);
    listRemove(h);
    tioSetHandle(NULL);
    freeHandle(h);
    return ok;
}

/* @ 0x41cc10 */
const char *tiohFileName(TIOHANDLE *h)
{
    return h->type == 1 || h->type == 3 ? h->name : "";
}

/* @ 0x41cc30 */
void tiohChangeFileName(TIOHANDLE *h, const char *name)
{
    if (h->type == 1 || h->type == 3)
        lstrcpynA(h->name, name, sizeof(h->name));
}

/* @ 0x41cc70 */
long tiohGetFileSize(TIOHANDLE *h)
{
    long at, size;
    switch (h->type) {
    case 1:
        at = ftell(h->file);
        fseek(h->file, 0, SEEK_END);
        size = ftell(h->file);
        fseek(h->file, at, SEEK_SET);
        return size;
    case 3:
        return (long)h->size;
    }
    return -1;
}

/* @ 0x41ccf0 */
void *tiohGetMemoryPtr(TIOHANDLE *h)
{
    return h->type == 3 ? h->mem : NULL;
}

/* @ 0x420040 / 0x420060 */
int tiohGetErrorState(TIOHANDLE *h)
{
    return (int)(cur(h)->flags >> 31);
}

void tiohSetErrorState(TIOHANDLE *h, int on)
{
    h = cur(h);
    if (on)
        h->flags |= 0x80000000u;
    else
        h->flags &= 0x7fffffffu;
}

/* ---- messages (0x41fd00 tioError, 0x41fe10 tioWarning): "<kind> file <name>; line <n>; <text>" to the
 * default handle's callback ---- */

static void message(const char *kind, TIOMSGPROC proc, const char *fmt, va_list ap)
{
    size_t n;
    strcpy(s_message, kind);
    if (s_cur && (s_cur->flags & 0x200) && s_cur->name[0])
        sprintf(s_message + strlen(s_message), "file %s; ", s_cur->name);
    if (s_cur && (s_cur->flags & 0x100))
        sprintf(s_message + strlen(s_message), "line %li; ", (long)s_cur->lineNo);
    n = strlen(s_message);
    if (!fmt)
        lstrcpynA(s_message + n, "Not enough memory", (int)(sizeof(s_message) - n));
    else
        _vsnprintf(s_message + n, sizeof(s_message) - n - 1, fmt, ap);
    s_message[sizeof(s_message) - 1] = 0;
    if (proc)
        proc("%s", s_message);
    else
        logLevel(5, "%s\n", s_message);
}

void __cdecl tioError(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    message("Error ", s_default ? s_default->onError : NULL, fmt, ap);
    va_end(ap);
}

void __cdecl tioWarning(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    message("Warning ", s_default ? s_default->onWarning : NULL, fmt, ap);
    va_end(ap);
}

/* ---- the binary wrappers (0x421cd0 - 0x422010): the current handle's procedures ---- */

typedef int (*FN_H)(TIOHANDLE *);
typedef unsigned (*FN_HU)(TIOHANDLE *);
typedef float (*FN_HF)(TIOHANDLE *);
typedef int (*FN_HSI)(TIOHANDLE *, char *, int);
typedef int (*FN_HP)(TIOHANDLE *, float *);
typedef int (*FN_HBUF)(TIOHANDLE *, void *, int, int);
typedef int (*FN_HV)(TIOHANDLE *, unsigned);
typedef int (*FN_HS)(TIOHANDLE *, const char *);
typedef int (*FN_HPW)(TIOHANDLE *, const unsigned *);
typedef int (*FN_HSEEK)(TIOHANDLE *, int, int);

int tiohbReadByte(TIOHANDLE *h) { return ((FN_H)h->proc[TIOP_READBYTE])(h); }
unsigned tiohbReadWord(TIOHANDLE *h) { return ((FN_HU)h->proc[TIOP_READWORD])(h); }
unsigned tiohbReadDWord(TIOHANDLE *h) { return ((FN_HU)h->proc[TIOP_READDWORD])(h); }
unsigned tiohbReadWordHF(TIOHANDLE *h) { return ((FN_HU)h->proc[TIOP_READWORDHF])(h); }
unsigned tiohbReadDWordHFHF(TIOHANDLE *h) { return ((FN_HU)h->proc[TIOP_READDWORDHF])(h); }
int tiohbReadString(TIOHANDLE *h, char *buf, int size) { return ((FN_HSI)h->proc[TIOP_READSTRING])(h, buf, size); }
int tiohbReadPoint2D(TIOHANDLE *h, float *p) { return ((FN_HP)h->proc[TIOP_READPOINT2])(h, p); }
int tiohbReadPoint3D(TIOHANDLE *h, float *p) { return ((FN_HP)h->proc[TIOP_READPOINT3])(h, p); }
float tiohbReadFloat(TIOHANDLE *h) { return ((FN_HF)h->proc[TIOP_READFLOAT])(h); }
float tiohbReadFloat3210(TIOHANDLE *h) { return ((FN_HF)h->proc[TIOP_READFLOATHF])(h); }
int tiohbRead(TIOHANDLE *h, void *buf, int size, int count) { return ((FN_HBUF)h->proc[TIOP_READ])(h, buf, size, count); }
int tiohbWriteByte(TIOHANDLE *h, int c) { return ((FN_HV)h->proc[TIOP_WRITEBYTE])(h, (unsigned)c); }
int tiohbWriteWord(TIOHANDLE *h, unsigned v) { return ((FN_HV)h->proc[TIOP_WRITEWORD])(h, v); }
int tiohbWriteDWord(TIOHANDLE *h, unsigned v) { return ((FN_HV)h->proc[TIOP_WRITEDWORD])(h, v); }
int tiohbWriteWordHF(TIOHANDLE *h, unsigned v) { return ((FN_HV)h->proc[TIOP_WRITEWORDHF])(h, v); }
int tiohbWriteDWordHFHF(TIOHANDLE *h, unsigned v) { return ((FN_HV)h->proc[TIOP_WRITEDWORDHF])(h, v); }
int tiohbWriteString(TIOHANDLE *h, const char *s) { return ((FN_HS)h->proc[TIOP_WRITESTRING])(h, s); }
int tiohbWritePoint2D(TIOHANDLE *h, const float *p) { return ((FN_HPW)h->proc[TIOP_WRITEPOINT2])(h, (const unsigned *)p); }
int tiohbWritePoint3D(TIOHANDLE *h, const float *p) { return ((FN_HPW)h->proc[TIOP_WRITEPOINT3])(h, (const unsigned *)p); }
int tiohbWrite(TIOHANDLE *h, void *buf, int size, int count) { return ((FN_HBUF)h->proc[TIOP_WRITE])(h, buf, size, count); }
int tiohbTell(TIOHANDLE *h) { return ((FN_H)h->proc[TIOP_TELL])(h); }
int tiohbSeek(TIOHANDLE *h, int offset, int whence) { return ((FN_HSEEK)h->proc[TIOP_SEEK])(h, offset, whence); }
int tiohbEof(TIOHANDLE *h) { return ((FN_H)h->proc[TIOP_EOF])(h); }

int tiohbWriteFloat(TIOHANDLE *h, float f)
{
    unsigned v;
    memcpy(&v, &f, 4);
    return ((FN_HV)h->proc[TIOP_WRITEFLOAT])(h, v);
}

int tiohbWriteFloat3210(TIOHANDLE *h, float f)
{
    unsigned v;
    memcpy(&v, &f, 4);
    return ((FN_HV)h->proc[TIOP_WRITEFLOATHF])(h, v);
}

/* @ 0x417e90  tag, end offset, and the extra dword of arrays (tag bit 0x400) and objects (kind 9) */
void tiohbReadChunk(TIOHANDLE *h, TIOCHUNK *c)
{
    h = cur(h);
    c->tag = (unsigned short)tiohbReadWord(h);
    c->end = tiohbReadDWord(h);
    if ((c->tag & 0x400) || (c->tag & 0xf000) == 0x9000)
        c->extra = tiohbReadDWord(h);
}

/* @ 0x417ee0  starts a chunk: the tag, the start offset as a placeholder end, the extra dword of arrays (tag bit
 * 0x400) and objects (kind 9); 0x417fd0 writes the real end */
void tiohbWriteChunk(TIOHANDLE *h, TIOCHUNK *c, unsigned tag, unsigned extra)
{
    h = cur(h);
    c->tag = (unsigned short)tag;
    c->extra = extra;
    c->end = (unsigned)tiohbTell(h);
    tiohbWriteWord(h, (unsigned short)c->tag);
    tiohbWriteDWord(h, c->end);
    if ((tag & 0x400) || (tag & 0xf000) == 0x9000)
        tiohbWriteDWord(h, c->extra);
}

/* @ 0x417f70  the header of a chunk of a known size: tag and end = here + 6 + size (arrays and objects write
 * nothing: the original has no extra dword to give them here) */
void tiohbWriteChunk_S(TIOHANDLE *h, unsigned tag, unsigned size)
{
    unsigned end;
    h = cur(h);
    end = (unsigned)tiohbTell(h) + size + 6;
    if (!(tag & 0x400) && (tag & 0xf000) != 0x9000) {
        tiohbWriteWord(h, tag & 0xffff);
        tiohbWriteDWord(h, end);
    }
}

/* @ 0x417fd0  ends a chunk of 0x417ee0: its tag and end written again at its start, back to the end */
void tiohbUpdateChunk(TIOHANDLE *h, TIOCHUNK *c)
{
    int end;
    h = cur(h);
    end = tiohbTell(h);
    tiohbSeek(h, (int)c->end, SEEK_SET);
    c->end = (unsigned)end;
    tiohbWriteWord(h, (unsigned short)c->tag);
    tiohbWriteDWord(h, c->end);
    tiohbSeek(h, end, SEEK_SET);
}

/* @ 0x418120  a WORD chunk (kind 2 added), the value's low word */
void tiohbChWriteWord(TIOHANDLE *h, unsigned id, unsigned v)
{
    h = cur(h);
    tiohbWriteChunk_S(h, id | 0x2000, 2);
    tiohbWriteWord(h, v & 0xffff);
}

/* @ 0x418160  a DWORD chunk (kind 3 added) */
void tiohbChWriteDWord(TIOHANDLE *h, unsigned id, unsigned v)
{
    h = cur(h);
    tiohbWriteChunk_S(h, id | 0x3000, 4);
    tiohbWriteDWord(h, v);
}

/* @ 0x418190  a STRING chunk (kind 4 added), the string with its terminating zero */
void tiohbChWriteString(TIOHANDLE *h, unsigned id, const char *s)
{
    h = cur(h);
    tiohbWriteChunk_S(h, id | 0x4000, (unsigned)strlen(s) + 1);
    tiohbWriteString(h, s);
}

/* @ 0x4181d0  a FLOAT chunk (kind 5 added); the float passed as its bits (the original pushes the dword as it
 * is, so not even a signalling NaN is changed on the way) */
void tiohbChWriteFloat(TIOHANDLE *h, unsigned id, unsigned bits)
{
    h = cur(h);
    tiohbWriteChunk_S(h, id | 0x5000, 4);
    ((FN_HV)h->proc[TIOP_WRITEFLOAT])(h, bits);
}

/* @ 0x418350  a string chunk of the id (kind 4 added), up to size characters */
void tiohbChReadString(TIOHANDLE *h, unsigned id, char *out, int size)
{
    TIOCHUNK c;
    int i;
    h = cur(h);
    tiohbReadChunk(h, &c);
    if (c.tag != ((id | 0x4000) & 0xffff)) {
        tioError("STRING chunk %04X expected %04X", c.tag, id);
        return;
    }
    for (i = 0; i < size; i++) {
        out[i] = (char)tiohbReadByte(h);
        if (!out[i])
            return;
    }
}
