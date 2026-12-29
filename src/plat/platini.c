/* Our own reader / writer of the rebuild's ini files (new code, not in the original; 2026-11-17, include\plat.h,
 * _re\research\reimpl\linux.md): GetPrivateProfileStringA / GetPrivateProfileIntA / WritePrivateProfileStringA as
 * the rebuild uses them (always a section and a key; RcCarsRe.ini, the -instance overlays, the mods' settings),
 * portable C, used by every build. The rules are Windows' (checked against the Windows functions on copies of the
 * real ini files by tools\initest.c, linux.md):
 *   - a line is "[section]" or "key=value"; names compare case-insensitively, the first matching section and the
 *     first matching key in it count; the key and the value lose their surrounding blanks, a value in matching
 *     quotes loses them; anything else (comments, blank lines) is kept as it is and never read;
 *   - a missing key / file gives the default (its trailing blanks removed); the result is cut to the buffer;
 *   - Get...Int: the value's leading decimal number (an optional sign), the default when the key is missing;
 *   - writing: an existing key's line becomes "key=value" (the key as written by the caller); a missing key goes
 *     after the section's last key line; a missing section is added at the end with its key; NULL deletes the key;
 *     the rest of the file is kept byte for byte (its line ends too); new lines end with CR LF.
 * One exception (2026-12-29): in the exe's own settings a comment may stand behind the value (platIniComment); it is
 * not part of the value and stays when the value is written. */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "plat.h"

#ifndef _WIN32
#include <strings.h>
#define _stricmp strcasecmp
#endif

typedef struct INILINE {
    size_t start, end;              /* the line's bytes [start, end) without its line end */
    size_t next;                    /* the next line's start */
} INILINE;

static char *readAll(const char *path, size_t *len)
{
    FILE *f = platFopen(path, "rb");
    char *d;
    long n;
    *len = 0;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = (char *)malloc((size_t)(n > 0 ? n : 0) + 1);
    if (d && n > 0 && fread(d, 1, (size_t)n, f) != (size_t)n) {
        free(d);
        d = NULL;
    }
    fclose(f);
    if (d) {
        d[n > 0 ? n : 0] = 0;
        *len = (size_t)(n > 0 ? n : 0);
    }
    return d;
}

static int nextLine(const char *d, size_t len, size_t pos, INILINE *l)
{
    size_t e = pos;
    if (pos >= len)
        return 0;
    while (e < len && d[e] != '\n')
        e++;
    l->start = pos;
    l->next = e < len ? e + 1 : len;
    if (e > pos && d[e - 1] == '\r')
        e--;
    l->end = e;
    return 1;
}

/* trimmed [a, b) of the line */
static void trim(const char *d, size_t *a, size_t *b)
{
    while (*a < *b && (d[*a] == ' ' || d[*a] == '\t'))
        (*a)++;
    while (*b > *a && (d[*b - 1] == ' ' || d[*b - 1] == '\t'))
        (*b)--;
}

static int nameIs(const char *d, size_t a, size_t b, const char *name)
{
    size_t n = strlen(name), i;
    if (b - a != n)
        return 0;
    for (i = 0; i < n; i++)
        if (tolower((unsigned char)d[a + i]) != tolower((unsigned char)name[i]))
            return 0;
    return 1;
}

/* a section header: its name's [a, b) */
static int isSection(const char *d, const INILINE *l, size_t *a, size_t *b)
{
    size_t s = l->start, e = l->end, c;
    trim(d, &s, &e);
    if (s >= e || d[s] != '[')
        return 0;
    for (c = s + 1; c < e && d[c] != ']'; c++)
        ;
    if (c >= e)
        return 0;
    *a = s + 1;
    *b = c;
    trim(d, a, b);
    return 1;
}

/* where the value of [s, s + n) ends when a comment may stand behind it ("0  ; 0 = off, 1 = on"): the length up to the
 * blanks before a ';' that follows a blank (or stands first); in a quoted value only behind the closing quote */
size_t platIniComment(const char *s, size_t n)
{
    size_t i = 0, j;
    while (i < n && (s[i] == ' ' || s[i] == '\t'))
        i++;
    if (i < n && (s[i] == '"' || s[i] == '\''))
        for (j = i + 1; j < n; j++)
            if (s[j] == s[i]) {
                size_t k = j + 1;
                while (k < n && (s[k] == ' ' || s[k] == '\t' || s[k] == '\r'))
                    k++;
                if (k == n)
                    return n;
                if (s[k] == ';')
                    return j + 1;
            }
    for (j = i; j < n; j++)
        if (s[j] == ';' && (j == i || s[j - 1] == ' ' || s[j - 1] == '\t')) {
            while (j && (s[j - 1] == ' ' || s[j - 1] == '\t'))
                j--;
            return j;
        }
    return n;
}

/* the exe's own settings (RcCarsRe.ini, an instance's RcCarsRe.instN.ini) have comments behind their values; every
 * other file (the mods' settings) is read by Windows' rules, where a ';' belongs to the value */
static int hasComments(const char *path)
{
    const char *n = path, *p;
    for (p = path; *p; p++)
        if (*p == '\\' || *p == '/')
            n = p + 1;
    return nameIs(n, 0, strlen(n) < 8 ? strlen(n) : 8, "RcCarsRe");
}

/* a key line: the key's [ka, kb) and the value's [va, vb) */
static int isKey(const char *d, const INILINE *l, int comments, size_t *ka, size_t *kb, size_t *va, size_t *vb)
{
    size_t s = l->start, e = l->end, eq;
    for (eq = s; eq < e && d[eq] != '='; eq++)
        ;
    if (eq >= e)
        return 0;
    *ka = s, *kb = eq;
    trim(d, ka, kb);
    *va = eq + 1, *vb = comments ? eq + 1 + platIniComment(d + eq + 1, e - eq - 1) : e;
    trim(d, va, vb);
    return 1;
}

typedef struct INIFIND {
    int secFound;
    size_t secLine;                 /* the header line's start */
    size_t lastKeyNext;             /* after the section's last key line (or its header) */
    int keyFound;
    INILINE key;
    size_t ka, va, vb;
} INIFIND;

static void find(const char *d, size_t len, int comments, const char *sec, const char *key, INIFIND *r)
{
    size_t pos = 0, a, b, ka, kb, va, vb;
    INILINE l;
    int in = 0;
    memset(r, 0, sizeof(*r));
    while (nextLine(d, len, pos, &l)) {
        pos = l.next;
        if (isSection(d, &l, &a, &b)) {
            if (in)
                break;              /* the first matching section only */
            if (nameIs(d, a, b, sec)) {
                in = 1;
                r->secFound = 1;
                r->secLine = l.start;
                r->lastKeyNext = l.next;
            }
            continue;
        }
        if (!in || !isKey(d, &l, comments, &ka, &kb, &va, &vb))
            continue;
        r->lastKeyNext = l.next;
        if (!r->keyFound && nameIs(d, ka, kb, key)) {
            r->keyFound = 1;
            r->key = l;
            r->ka = ka;
            r->va = va;
            r->vb = vb;
        }
    }
}

unsigned platIniGetString(const char *sec, const char *key, const char *def, char *out, unsigned size,
                          const char *path)
{
    size_t len, a, b, n;
    char *d = readAll(path, &len);
    INIFIND r;
    const char *src;
    if (!size)
        return 0;
    if (d)
        find(d, len, hasComments(path), sec, key, &r);
    if (d && r.keyFound) {
        a = r.va, b = r.vb;
        if (b - a >= 2 && (d[a] == '"' || d[a] == '\'') && d[b - 1] == d[a])
            a++, b--;
        src = d + a;
        n = b - a;
    } else {
        src = def ? def : "";
        n = strlen(src);
        while (n && src[n - 1] == ' ')
            n--;
    }
    if (n > size - 1)
        n = size - 1;
    memcpy(out, src, n);
    out[n] = 0;
    free(d);
    return (unsigned)n;
}

unsigned platIniGetInt(const char *sec, const char *key, int def, const char *path)
{
    char v[64], *p = v;
    unsigned x = 0;
    int neg = 0;
    platIniGetString(sec, key, "\x01\x02", v, sizeof(v), path);
    if (!strcmp(v, "\x01\x02") || !v[0])    /* (the key is missing or empty: the default) */
        return (unsigned)def;
    if (*p == '-' || *p == '+')
        neg = *p++ == '-';
    if (p[0] == '0' && p[1] == 'x') {      /* (Windows reads 0x hex too, not 0X) */
        for (p += 2; isxdigit((unsigned char)*p); p++)
            x = x * 16 + (unsigned)(isdigit((unsigned char)*p) ? *p - '0' : (tolower((unsigned char)*p) - 'a' + 10));
    } else
        while (*p >= '0' && *p <= '9')
            x = x * 10 + (unsigned)(*p++ - '0');
    return neg ? 0u - x : x;
}

/* the file as it is with one change: the key's value replaced (the line's key spelling and the blanks after the
 * value kept, as Windows does), the key's line removed from the key on (NULL; the blanks in front stay, as Windows), or "key=value" added after the section's last key
 * line / with a new section at the end; a file whose last line has no line end gets one (Windows does too) */
int platIniWrite(const char *sec, const char *key, const char *value, const char *path)
{
    size_t len, n = 0, cap;
    char *d = readAll(path, &len), *o;
    INIFIND r;
    FILE *f;
    int ok = 1;
    const char *quote = "";
    if (d)
        find(d, len, hasComments(path), sec, key, &r);
    else
        memset(&r, 0, sizeof(r));
    if (!r.keyFound && !value) {
        free(d);
        return 1;                   /* nothing to delete */
    }
    if (value && hasComments(path) && platIniComment(value, strlen(value)) < strlen(value))
        quote = strchr(value, '"') ? "'" : "\"";   /* (a name with " ;" in it) */
    cap = len + strlen(key) + strlen(sec) + (value ? strlen(value) : 0) + 20;
    o = (char *)malloc(cap);
    if (!o) {
        free(d);
        return 0;
    }
#define PUT(src, cnt) (memcpy(o + n, (src), (cnt)), n += (cnt))
    if (r.keyFound && value) {
        size_t eq = r.key.start;
        while (d[eq] != '=')
            eq++;
        PUT(d, eq + 1);
        PUT(quote, strlen(quote));
        PUT(value, strlen(value));
        PUT(quote, strlen(quote));
        if (r.vb < len && d[r.vb] == ';')
            PUT(" ", 1);
        PUT(d + r.vb, len - r.vb);
    } else if (r.keyFound) {         /* (Windows keeps the blanks in front of the key) */
        PUT(d, r.ka);
        PUT(d + r.key.next, len - r.key.next);
    } else {
        size_t at = r.secFound ? r.lastKeyNext : len;
        PUT(d, at);
        if (at && d[at - 1] != '\n')
            PUT("\r\n", 2);
        if (!r.secFound) {
            PUT("[", 1);
            PUT(sec, strlen(sec));
            PUT("]\r\n", 3);
        }
        PUT(key, strlen(key));
        PUT("=", 1);
        PUT(quote, strlen(quote));
        PUT(value, strlen(value));
        PUT(quote, strlen(quote));
        PUT("\r\n", 2);
        PUT(d + at, len - at);
    }
    if (n && o[n - 1] != '\n')
        PUT("\r\n", 2);
#undef PUT
    f = platFopen(path, "wb");
    if (!f)
        ok = 0;
    else {
        if (n && fwrite(o, 1, n, f) != n)
            ok = 0;
        if (fclose(f))
            ok = 0;
    }
    free(o);
    free(d);
    return ok;
}
