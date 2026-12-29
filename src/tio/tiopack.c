/* CREAT Studio pack files (tioPack*, 0x4200d0 - 0x421250) and whole-file loading.
 * A pack is a chunk stream (u16 tag, u32 absolute end, u32 extra when tag & 0x400):
 *     0x5210 root: float 1.0, 0x4011 name ("CREAT Studio Pack 1.0"), 0x4014 key ("CREATSTUDIOGames"),
 *            0x3012 u32 size of all names, 0x613 list (extra = count) of 0x220 entries
 *            {0x4021 name, 0x3022 size, 0x3023 offset, 0x3024 type}, 0x630 data (extra = count)
 *     every file: a 0x1431 chunk at its offset, extra = size, then the bytes; type 0x20 = XOR-encrypted
 * Names are relative to the pack's folder; lookups strip that folder from the full path (case-insensitive).
 * The original reads through tio handles; here a FILE per pack. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "tio.h"
#include "modfs.h"

#ifdef _M_IX86
typedef char tiopack_size_check[sizeof(TIOPACK) == 0x154 ? 1 : -1];
typedef char tiopackentry_size_check[sizeof(TIOPACKENTRY) == 0x10 ? 1 : -1];
#endif

static TIOPACK *s_packs[TIO_PACK_MAX];  /* 0x70de4c */

typedef struct CHUNK {
    unsigned tag, end, extra;
    long long data;                     /* first byte after the header */
} CHUNK;

/* tiohbReadChunk 0x417e90 for these streams */
static int readChunk(FILE *f, long long pos, CHUNK *c)
{
    unsigned char h[10];
    if (_fseeki64(f, pos, SEEK_SET) || fread(h, 1, 6, f) != 6)
        return 0;
    c->tag = h[0] | h[1] << 8;
    c->end = h[2] | h[3] << 8 | h[4] << 16 | (unsigned)h[5] << 24;
    c->extra = 0;
    c->data = pos + 6;
    if ((c->tag & 0x400) || (c->tag >> 12) == 9) {
        if (fread(h + 6, 1, 4, f) != 4)
            return 0;
        c->extra = h[6] | h[7] << 8 | h[8] << 16 | (unsigned)h[9] << 24;
        c->data += 4;
    }
    return 1;
}

static unsigned readDword(FILE *f, long long pos)
{
    unsigned char b[4] = {0};
    _fseeki64(f, pos, SEEK_SET);
    fread(b, 1, 4, f);
    return b[0] | b[1] << 8 | b[2] << 16 | (unsigned)b[3] << 24;
}

static void readString(FILE *f, const CHUNK *c, char *out, int size)
{
    long long n = (long long)c->end - c->data;
    if (n >= size)
        n = size - 1;
    if (n < 0)
        n = 0;
    _fseeki64(f, c->data, SEEK_SET);
    n = (long long)fread(out, 1, (size_t)n, f);
    out[n] = 0;
}

/* tfsReplaceDelim(s, '\\') */
static void backslashes(char *s)
{
    for (; *s; s++)
        if (*s == '/')
            *s = '\\';
}

/* @ 0x421250  one 0x220 directory entry */
static void readEntry(TIOPACK *p, const CHUNK *list, TIOPACKENTRY *e)
{
    long long pos = list->data;
    CHUNK c;
    char name[0x104];
    while (pos < list->end && readChunk(p->file, pos, &c)) {
        switch (c.tag) {
        case 0x3024:
            e->type = readDword(p->file, c.data);
            break;
        case 0x3022:
            e->size = readDword(p->file, c.data);
            break;
        case 0x3023:
            e->offset = readDword(p->file, c.data);
            break;
        case 0x4021: {
            unsigned n;
            readString(p->file, &c, name, sizeof(name));
            backslashes(name);
            n = (unsigned)strlen(name) + 1;
            if (p->names && p->namesUsed + n <= p->namesSize + 10) {
                e->name = p->names + p->namesUsed;
                memcpy(e->name, name, n);
                p->namesUsed += n;
            }
            break;
        }
        default:
            logWarn("Wrong chunk ID 0x%08X (0x%08X expected)", c.tag, 0x5210);
            break;
        }
        pos = c.end;
    }
}

/* @ 0x4200d0  key = the decryption key; the pack's own 0x4014 string replaces it */
TIOPACK *tioPackLoadRoot(const char *path, const char *key)
{
    TIOPACK *p;
    CHUNK root, c, e;
    long long pos;
    int slot, i;
    for (slot = 0; slot < TIO_PACK_MAX && s_packs[slot]; slot++)
        ;
    if (slot == TIO_PACK_MAX)
        return NULL;
    p = (TIOPACK *)memCalloc(1, sizeof(TIOPACK));
    if (!p)
        return NULL;
    p->magic = TIO_PACK_MAGIC;
    p->mode = -100;
    lstrcpynA(p->path, path, sizeof(p->path));
    lstrcpynA(p->key, key ? key : g_sysDir, sizeof(p->key));
    p->file = fopen(path, "rb");
    if (!p->file) {
        memFree(p);
        return NULL;
    }
    if (!readChunk(p->file, 0, &root) || root.tag != 0x5210) {
        logErr("Wrong chunk ID 0x%08X (0x%08X expected)", root.tag & 0xffff, 0x5210);
        fclose(p->file);
        memFree(p);
        return NULL;
    }
    s_packs[slot] = p;
    for (pos = root.data + 4; pos < root.end; pos = c.end) {    /* + the float 1.0 */
        if (!readChunk(p->file, pos, &c) || c.end <= pos)
            goto fail;
        switch (c.tag) {
        case 0x3012:
            p->namesSize = readDword(p->file, c.data);
            p->names = (char *)memCalloc(1, p->namesSize + 10);
            p->namesUsed = 0;
            break;
        case 0x613:
            p->count = (int)c.extra;
            p->entries = (TIOPACKENTRY *)memCalloc(p->count, sizeof(TIOPACKENTRY));
            if (!p->entries)
                goto fail;
            for (i = 0, e.end = 0, pos = c.data; pos < c.end; pos = e.end, i++) {
                if (!readChunk(p->file, pos, &e) || e.end <= pos)
                    goto fail;
                if (e.tag != 0x220) {
                    logWarn("Wrong chunk ID 0x%08X (0x%08X expected)", e.tag, 0x220);
                    break;
                }
                if (i >= p->count) {
                    logErr("Unexpected chunk ID 0x%08X (too many entries)", 0x220);
                    break;
                }
                readEntry(p, &e, &p->entries[i]);
            }
            break;
        case 0x630:
            if ((int)c.extra != p->count)
                logWarn("Wrong chunk 0x%08X length (%i, %i)", c.tag, c.extra, p->count);
            p->dataTag = c.tag;
            p->dataEnd = c.end;
            p->dataCount = (int)c.extra;
            break;
        case 0x4011:
            break;
        case 0x4014:
            readString(p->file, &c, p->key, sizeof(p->key));
            break;
        default:
            logWarn("Wrong chunk ID 0x%08X", c.tag);
            break;
        }
    }
    logMsg("Pack %s: %i files", path, p->count);
    return p;
fail:
    s_packs[slot] = NULL;
    fclose(p->file);
    memFree(p->entries);
    memFree(p->names);
    memFree(p);
    return NULL;
}

/* @ 0x4205a0  NULL frees every pack */
int tioPackFreeRoot(TIOPACK *pack)
{
    int i;
    if (!pack) {
        for (i = 0; i < TIO_PACK_MAX; i++)
            if (s_packs[i])
                tioPackFreeRoot(s_packs[i]);
        return 1;
    }
    if (pack->magic != TIO_PACK_MAGIC)
        return 0;
    for (i = 0; i < TIO_PACK_MAX; i++)
        if (s_packs[i] == pack) {
            s_packs[i] = NULL;
            break;
        }
    if (i == TIO_PACK_MAX)
        return 0;
    memFree(pack->entries);
    memFree(pack->names);
    if (pack->file)
        fclose(pack->file);
    memFree(pack);
    return 1;
}

/* the path relative to the pack's folder (tfsGetPath of the pack), or NULL when it is outside */
static const char *relativeName(const TIOPACK *p, const char *name, char *out, int size)
{
    const char *slash = strrchr(p->path, '\\');
    const char *slash2 = strrchr(p->path, '/');
    size_t dirLen;
    if (slash2 > slash)
        slash = slash2;
    dirLen = slash ? (size_t)(slash - p->path) + 1 : 0;   /* tfsGetPath keeps the separator */
    if (strlen(name) <= dirLen || _strnicmp(p->path, name, dirLen))
        return NULL;
    name += dirLen;
    if (*name == '/' || *name == '\\')
        name++;
    lstrcpynA(out, name, size);
    backslashes(out);
    return out;
}

/* @ 0x420d50  pack NULL searches every pack; *offset = first data byte */
int tioPackFindFile(TIOPACK *pack, const char *name, unsigned *offset, unsigned *size, TIOPACK **found,
                    unsigned *type)
{
    char rel[0x104];
    CHUNK c;
    int i;
    if (!pack) {
        for (i = 0; i < TIO_PACK_MAX; i++)
            if (s_packs[i] && tioPackFindFile(s_packs[i], name, offset, size, found, type))
                return 1;
        return 0;
    }
    if (pack->magic != TIO_PACK_MAGIC || !relativeName(pack, name, rel, sizeof(rel)))
        return 0;
    for (i = 0; i < pack->count; i++) {
        TIOPACKENTRY *e = &pack->entries[i];
        if (!e->name || _stricmp(e->name, rel))
            continue;
        if (readChunk(pack->file, e->offset, &c) && c.tag == 0x1431 && c.extra == e->size) {
            *offset = (unsigned)c.data;
            *size = e->size;
            if (type)
                *type = e->type;
            if (found)
                *found = pack;
            return 1;
        }
        logWarn("Skip pack file %s: wrong entry header", rel);
        return 0;
    }
    return 0;
}

/* @ 0x421190  XOR with the key; after each pass over the key every key byte becomes k * 3 + 1. The end of the
 * key is the next zero byte, so a key byte that becomes 0 shortens the cycle (like the original). */
int tioPackDecrypt(const TIOPACK *pack, unsigned char *data, int size)
{
    unsigned char key[32];
    int len, i, n;
    if (!pack || pack->magic != TIO_PACK_MAGIC)
        return 0;
    if (!pack->key[0])
        return 1;
    memset(key, 0, sizeof(key));
    strncpy((char *)key, pack->key, 0x1f);
    len = (int)strlen((const char *)key);
    for (i = 0, n = 0; n < size; n++) {
        unsigned char next = key[i + 1];
        data[n] ^= key[i++];
        if (!next) {
            int j;
            for (j = 0; j < len; j++)
                key[j] = (unsigned char)(key[j] * 3 + 1);
            i = 0;
        }
    }
    return 1;
}

/* tfsCompareMask: '*' and '?' wildcards, case-insensitive */
static int maskMatch(const char *mask, const char *s)
{
    for (; *mask; mask++, s++) {
        if (*mask == '*') {
            for (; *s; s++)
                if (maskMatch(mask + 1, s))
                    return 1;
            return maskMatch(mask + 1, s);
        }
        if (!*s || (*mask != '?' && toupper((unsigned char)*mask) != toupper((unsigned char)*s)))
            return 0;
    }
    return !*s;
}

/* @ 0x420ff0  the index-th pack file matching a full-path mask: its name without the folder */
int tioPackFindMask(const char *mask, int index, char *name, unsigned *type)
{
    char rel[0x104];
    int i, k;
    for (i = 0; i < TIO_PACK_MAX; i++) {
        TIOPACK *p = s_packs[i];
        if (!p || !relativeName(p, mask, rel, sizeof(rel)))
            continue;
        for (k = 0; k < p->count; k++) {
            const char *n = p->entries[k].name, *base;
            if (!n || !maskMatch(rel, n))
                continue;
            if (index-- > 0)
                continue;
            base = strrchr(n, '\\');
            lstrcpynA(name, base ? base + 1 : n, 0x100);
            if (type)
                *type = p->entries[k].type;
            return 1;
        }
    }
    return 0;
}

/* @ 0x41e0a0 (the pack part of tioInitFile for reading, as a whole buffer) */
static void *packLoad(const char *path, unsigned *size)
{
    TIOPACK *p = NULL;
    unsigned offset, n, type = 0;
    unsigned char *buf;
    if (!tioPackFindFile(NULL, path, &offset, &n, &p, &type))
        return NULL;
    buf = (unsigned char *)memCalloc(1, n + 1);
    if (!buf)
        return NULL;
    if (_fseeki64(p->file, offset, SEEK_SET) || fread(buf, 1, n, p->file) != n) {
        memFree(buf);
        return NULL;
    }
    if (type & 0x20)
        tioPackDecrypt(p, buf, (int)n);
    if (size)
        *size = n;
    return buf;
}

void *tioLoadFile(const char *path, unsigned *size)
{
    void *buf;
    FILE *f;
    long n;
    if (modsOn() && (buf = modsLoad(path, size)) != NULL)  /* modern: a mod's file first (modfs.c) */
        return buf;
    buf = packLoad(path, size);
    if (buf)
        return buf;
    f = fopen(path, "rb");
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = n >= 0 ? memCalloc(1, (size_t)n + 1) : NULL;
    if (buf && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        memFree(buf);
        buf = NULL;
    }
    fclose(f);
    if (buf && size)
        *size = (unsigned)n;
    return buf;
}

int tioGameFileExists(const char *path)
{
    unsigned offset, size;
    if (tioPackFindFile(NULL, path, &offset, &size, NULL, NULL))
        return 1;
    return platFileAttr(path) != PLAT_ATTR_NONE;
}

int tioFileExists(const char *path)
{
    return (modsOn() && modsExists(path)) || tioGameFileExists(path);   /* modern: or a mod's (modfs.c) */
}

/* the index-th file matching a full-path mask, in the packs first, then on the disk: its name without the
 * folder (tioFindFirstFile / tioFindNextFile of the original, as an index); *count = the files found when index is
 * past them */
static int findGameFile(const char *mask, int index, char *name, int *count)
{
    PLATFINDDATA fd;
    HANDLE h;
    char found[0x100];
    int n = 0;
    *count = 0;
    while (tioPackFindMask(mask, n, found, NULL)) {
        if (n == index) {
            lstrcpynA(name, found, 0x100);
            return 1;
        }
        n++;
    }
    *count = n;
    h = platFindFirst(mask, &fd);
    if (h == PLAT_FIND_NONE)
        return 0;
    do {
        if (fd.dwFileAttributes & PLAT_ATTR_DIR)
            continue;
        if (n++ == index) {
            lstrcpynA(name, fd.cFileName, 0x100);
            platFindClose(h);
            return 1;
        }
    } while (platFindNext(h, &fd));
    platFindClose(h);
    *count = n;
    return 0;
}

/* modern: after the game's files the mods' files that the game has not got (modfs.c) */
int tioFindFile(const char *mask, int index, char *name)
{
    int n;
    if (findGameFile(mask, index, name, &n))
        return 1;
    return modsOn() && modsFindExtra(mask, index - n, name, tioGameFileExists);
}
