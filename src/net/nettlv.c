/* The session / player data containers of the engine's NET layer (RCCARS.exe 0x49a2f0 .. 0x49a500): a 12-byte
 * header {u32 capacity, u32 used, u32 ptr} and entries [u32 FourCC][u32 len][len bytes]. The game layer fills them
 * with its settings (gmRaceNet 0x4a81d0 / 0x4a88c0) and the whole buffer, header included, is the session's
 * application data / a player's peer info data on the wire; the receiver fixes the header (0x49a370) and reads the
 * entries back (0x49a490). Read from the decompiles of 0x49a2f0, 0x49a340, 0x49a350, 0x49a370, 0x49a3a0,
 * 0x49a400, 0x49a490, 0x49a500; compared with the original by harness\nettest.c.
 * Modern (x64): the header's ptr field is not a pointer here - it stays 0 in the buffer and the entries are always
 * at base + 12 (the original's 0x49a500 sets ptr to exactly that); 0x49a490 copies at most the caller's size (the
 * original copies the entry's own length, which a hostile peer could make larger than the destination). */
#include <stdlib.h>
#include <string.h>
#include "net.h"

static unsigned char *data0(NETTLV *t)  /* 0x49a500: the entries begin after the header */
{
    return (unsigned char *)t + sizeof(NETTLV);
}

/* @ 0x49a2f0  a container of size bytes (more than 0x14), zeroed, empty */
NETTLV *netTlvCreate(unsigned size)
{
    NETTLV *t;
    if (size <= 0x14)
        return NULL;
    t = (NETTLV *)calloc(1, size);
    if (!t)
        return NULL;
    t->cap = size - (unsigned)sizeof(NETTLV);
    t->used = 0;
    t->ptr = 0;
    return t;
}

/* @ 0x535930 (the allocator's free) */
void netTlvFree(NETTLV *t)
{
    free(t);
}

/* @ 0x49a340 */
void netTlvClear(NETTLV *t)
{
    if (t)
        t->used = 0;
}

/* @ 0x49a350  the buffer to send and its size: the header and the entries */
void *netTlvGetBuffer(NETTLV *t, int *size)
{
    if (!t || !size)
        return NULL;
    *size = (int)t->used + (int)sizeof(NETTLV);
    return t;
}

/* @ 0x49a370  a received buffer: its used size must be the received size less the header; the capacity becomes
 * the used size */
NETTLV *netTlvAttach(void *buf, int size)
{
    NETTLV *t = (NETTLV *)buf;
    if (!t || size < (int)sizeof(NETTLV) || (int)t->used + (int)sizeof(NETTLV) != size)
        return NULL;
    t->cap = t->used;
    t->ptr = 0;
    return t;
}

/* @ 0x49a3a0  the entry with the tag: its data (NULL: none), *len its length (the last length read when none) */
void *netTlvFind(NETTLV *t, unsigned tag, unsigned *len)
{
    unsigned char *p, *q, *end;
    unsigned n = 0;
    if (!t || !tag || t->cap + 1u <= t->used)
        return NULL;
    p = data0(t);
    end = p + t->used;
    q = p;
    while (p < end) {
        unsigned tg;
        memcpy(&tg, p, 4);
        memcpy(&n, p + 4, 4);
        q = p + 8;
        if (tg == tag)
            break;
        if (n > (unsigned)(end - q))        /* (rebuild only: a length past the end stops the walk) */
            n = (unsigned)(end - q);
        p = q + n;
        q = p;
    }
    if (len)
        *len = n;
    return q != end ? q : NULL;
}

/* @ 0x49a400  a new entry (a tag already present: refused; no room: refused) */
int netTlvAdd(NETTLV *t, unsigned tag, const void *data, unsigned len)
{
    unsigned char *p;
    if (!t || !tag || (len != 0 && !data))
        return 0;
    if (netTlvFind(t, tag, NULL) || t->used + 8 + len > t->cap)
        return 0;
    p = data0(t) + t->used;
    memcpy(p, &tag, 4);
    memcpy(p + 4, &len, 4);
    if (len)
        memcpy(p + 8, data, len);
    t->used += len + 8;
    return 1;
}

/* @ 0x49a490  an entry's data into out (modern: at most len bytes), *got its length */
int netTlvGet(NETTLV *t, unsigned tag, void *out, unsigned len, unsigned *got)
{
    unsigned n = 0;
    const void *p;
    if (!t || !out)
        return 0;
    if (got)
        *got = 0;
    p = netTlvFind(t, tag, &n);
    if (!p)
        return 0;
    if (n > len)
        n = len;
    memcpy(out, p, n);
    if (got)
        *got = n;
    return 1;
}
