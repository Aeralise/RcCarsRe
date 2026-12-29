/* RCCars.crs (the CREAT Studio configuration file): the reader keeps everything 0x403f40 writes, in the file's order,
 * and crsWrite is the port of 0x403f40's output:
 *   'CSRC', u32 version (0x20000), u32 n + title (n with its zero), u32 n + comment, u32 sections, u32 0;
 *   per section: 'CSRC', u32 n + name, u32 variables, u32 0;
 *   per variable: 'CSRC', u32 n + name, u16 type, u16 size, u32 +0x2c (a string's room), the data (types 1 and 4:
 *   4 bytes; 2 and 3: size bytes when size is not 0; 5 and 6: size bytes; others: none), u32 0.
 * Before writing a variable the original calls its change procedure (+0x34) with 6, so a registered variable can
 * refresh its value; the rebuild has no registered variables, so the stored value is written.
 * New variables / sections go to the front of their list (hypothesis: the game's file lists the sections' variables
 * in the reverse of their registration order, e.g. ChatMessages Message7 .. Message1).
 * Checked by harness\crstest.c: the game's own RCCars.crs / .bak (written by the original) read and written again
 * come back byte for byte. Pure C (malloc), so the harness links it. */
#include <stdlib.h>
#include <string.h>
#include "crsfile.h"

typedef struct RD {
    const unsigned char *d;
    unsigned size, pos;
    int bad;
} RD;

static unsigned u32(RD *r)
{
    unsigned v;
    if (r->pos + 4 > r->size) {
        r->bad = 1;
        return 0;
    }
    v = r->d[r->pos] | r->d[r->pos + 1] << 8 | r->d[r->pos + 2] << 16 | (unsigned)r->d[r->pos + 3] << 24;
    r->pos += 4;
    return v;
}

static unsigned u16(RD *r)
{
    unsigned v;
    if (r->pos + 2 > r->size) {
        r->bad = 1;
        return 0;
    }
    v = r->d[r->pos] | r->d[r->pos + 1] << 8;
    r->pos += 2;
    return v;
}

static void str(RD *r, char *out, unsigned room)
{
    unsigned n = u32(r);
    if (r->bad || r->pos + n > r->size || n > room) {
        r->bad = 1;
        return;
    }
    memset(out, 0, room);
    memcpy(out, r->d + r->pos, n);
    out[room - 1] = 0;
    r->pos += n;
}

static int magic(RD *r)
{
    if (r->pos + 4 > r->size || memcmp(r->d + r->pos, "CSRC", 4)) {
        r->bad = 1;
        return 0;
    }
    r->pos += 4;
    return 1;
}

static unsigned dataBytes(unsigned type, unsigned size)
{
    switch (type) {
    case 1:
    case 4:
        return 4;
    case 2:
    case 3:
    case 5:
    case 6:
        return size;
    }
    return 0;
}

CRSDOC *crsParse(const unsigned char *d, unsigned size)
{
    RD r;
    CRSDOC *doc;
    CRSSECT **ps;
    unsigned ns, s, nv, v;
    r.d = d, r.size = size, r.pos = 0, r.bad = 0;
    if (!magic(&r))
        return NULL;
    if (!(doc = (CRSDOC *)calloc(1, sizeof(CRSDOC))))
        return NULL;
    doc->version = u32(&r);
    str(&r, doc->title, sizeof(doc->title));
    str(&r, doc->comment, sizeof(doc->comment));
    ns = u32(&r);
    u32(&r);
    ps = &doc->sects;
    for (s = 0; s < ns && !r.bad; s++) {
        CRSSECT *sec = (CRSSECT *)calloc(1, sizeof(CRSSECT));
        CRSVAR **pv;
        if (!sec || !magic(&r)) {
            free(sec);
            break;
        }
        *ps = sec;
        ps = &sec->next;
        str(&r, sec->name, sizeof(sec->name));
        nv = u32(&r);
        u32(&r);
        pv = &sec->vars;
        for (v = 0; v < nv && !r.bad; v++) {
            CRSVAR *x = (CRSVAR *)calloc(1, sizeof(CRSVAR));
            unsigned n;
            if (!x || !magic(&r)) {
                free(x);
                break;
            }
            *pv = x;
            pv = &x->next;
            str(&r, x->name, sizeof(x->name));
            x->type = (unsigned short)u16(&r);
            x->size = (unsigned short)u16(&r);
            x->cap = u32(&r);
            n = dataBytes(x->type, x->size);
            if (r.bad || r.pos + n > r.size) {
                r.bad = 1;
                break;
            }
            x->data = (unsigned char *)calloc(1, n + 1);
            if (n)
                memcpy(x->data, r.d + r.pos, n);
            r.pos += n;
            u32(&r);
        }
    }
    if (r.bad) {
        crsFree(doc);
        return NULL;
    }
    return doc;
}

typedef struct WR {
    unsigned char *d;
    unsigned size, cap;
} WR;

static void put(WR *w, const void *p, unsigned n)
{
    if (w->size + n > w->cap) {
        unsigned c = (w->cap ? w->cap * 2 : 0x2000) + n;
        unsigned char *d = (unsigned char *)realloc(w->d, c);
        if (!d)
            return;
        w->d = d;
        w->cap = c;
    }
    if (n)
        memcpy(w->d + w->size, p, n);
    w->size += n;
}

static void put32(WR *w, unsigned v)
{
    unsigned char b[4];
    b[0] = (unsigned char)v, b[1] = (unsigned char)(v >> 8), b[2] = (unsigned char)(v >> 16),
    b[3] = (unsigned char)(v >> 24);
    put(w, b, 4);
}

static void putStr(WR *w, const char *s)
{
    unsigned n = (unsigned)strlen(s) + 1;
    put32(w, n);
    put(w, s, n);
}

/* @ 0x403f40  (the bytes; the caller writes them and makes the .bak) */
unsigned char *crsWrite(const CRSDOC *doc, unsigned *size)
{
    WR w = {NULL, 0, 0};
    const CRSSECT *s;
    const CRSVAR *v;
    unsigned n;
    put(&w, "CSRC", 4);
    put32(&w, 0x20000);
    putStr(&w, doc->title);
    putStr(&w, doc->comment);
    for (n = 0, s = doc->sects; s; s = s->next)
        n++;
    put32(&w, n);
    put32(&w, 0);
    for (s = doc->sects; s; s = s->next) {
        unsigned char t[2];
        put(&w, "CSRC", 4);
        putStr(&w, s->name);
        for (n = 0, v = s->vars; v; v = v->next)
            n++;
        put32(&w, n);
        put32(&w, 0);
        for (v = s->vars; v; v = v->next) {
            put(&w, "CSRC", 4);
            putStr(&w, v->name);
            t[0] = (unsigned char)v->type, t[1] = (unsigned char)(v->type >> 8);
            put(&w, t, 2);
            t[0] = (unsigned char)v->size, t[1] = (unsigned char)(v->size >> 8);
            put(&w, t, 2);
            put32(&w, v->cap);
            n = dataBytes(v->type, v->size);
            if (n && v->data)
                put(&w, v->data, n);
            put32(&w, 0);
        }
    }
    *size = w.size;
    return w.d;
}

void crsFree(CRSDOC *doc)
{
    CRSSECT *s, *sn;
    CRSVAR *v, *vn;
    if (!doc)
        return;
    for (s = doc->sects; s; s = sn) {
        sn = s->next;
        for (v = s->vars; v; v = vn) {
            vn = v->next;
            free(v->data);
            free(v);
        }
        free(s);
    }
    free(doc);
}

CRSSECT *crsSection(CRSDOC *doc, const char *name, int create)
{
    CRSSECT *s;
    if (!doc || !name)
        return NULL;
    for (s = doc->sects; s; s = s->next)
        if (!_stricmp(s->name, name))
            return s;
    if (!create || !(s = (CRSSECT *)calloc(1, sizeof(CRSSECT))))
        return NULL;
    strncpy(s->name, name, sizeof(s->name) - 1);
    s->next = doc->sects;           /* to the front (see the file header) */
    doc->sects = s;
    return s;
}

CRSVAR *crsVar(CRSDOC *doc, const char *sect, const char *name, int create)
{
    CRSSECT *s = crsSection(doc, sect, create);
    CRSVAR *v;
    if (!s || !name)
        return NULL;
    for (v = s->vars; v; v = v->next)
        if (!_stricmp(v->name, name))
            return v;
    if (!create || !(v = (CRSVAR *)calloc(1, sizeof(CRSVAR))))
        return NULL;
    strncpy(v->name, name, sizeof(v->name) - 1);
    v->next = s->vars;              /* to the front (see the file header) */
    s->vars = v;
    return v;
}

/* a value: type 1 / 4 a dword; 2 a string (size with its zero, the room kept or at least the size); 3 / 5 / 6 bytes */
int crsSetData(CRSVAR *v, unsigned type, const void *data, unsigned size)
{
    unsigned char *d;
    unsigned n = (type == 1 || type == 4) ? 4 : size;
    if (!v || !(d = (unsigned char *)calloc(1, n + 1)))
        return 0;
    if (n && data)
        memcpy(d, data, n);
    free(v->data);
    v->data = d;
    v->type = (unsigned short)type;
    v->size = (unsigned short)((type == 1 || type == 4) ? 4 : size);
    if (type == 2 && v->cap < size)
        v->cap = size;
    if (type == 3)
        v->cap = size;
    return 1;
}
