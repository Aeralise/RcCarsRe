/* Localisation tables (Language\Game|System\<language>.tbl): crsLoadTable 0x401410, reader 0x401920,
 * crsGetString 0x401510, crsFreeTable. Format: chunks "HSRC" version, "CSRC" key/step, "LSRC" language name,
 * "DSRC" entries; every string byte is XORed with the low byte of a running key (key += step per byte). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "mem.h"
#include "modfs.h"
#include "modern.h"

typedef struct CRSITEM {
    unsigned id, id2;
    char *str;
} CRSITEM;

typedef struct CRSTABLE {
    unsigned version;           /* 0x00 */
    char name[0x40];            /* 0x04 */
    unsigned key, step;         /* 0x44 */
    unsigned count;             /* 0x4c */
    CRSITEM *items;             /* 0x50 */
    char *pool;                 /* 0x54 */
} CRSTABLE;

#ifdef _M_IX86     /* the original 32-bit layout; pointers make it larger in the 64-bit build */
typedef char crstable_size_check[sizeof(CRSTABLE) == 0x58 ? 1 : -1];
#endif

static CRSTABLE *s_table;       /* 0x57dd40 current language table */

#define TAG(a, b, c, d) ((unsigned)(a) | (unsigned)(b) << 8 | (unsigned)(c) << 16 | (unsigned)(d) << 24)

/* @ 0x401920 */
static int crsReadTable(CRSTABLE *t, FILE *f)
{
    unsigned running = 0, tag, size;
    int failed = 0, wide = 0;
    for (;;) {
        long start = ftell(f);
        if (fread(&tag, 4, 1, f) != 1 || fread(&size, 4, 1, f) != 1)
            break;
        logLevel(5, "Load table: entry %08X (%i)\n", tag, size);
        if (tag == TAG('C', 'S', 'R', 'C')) {
            if (size < 0x10 || fread(&t->key, 4, 1, f) != 1 || fread(&t->step, 4, 1, f) != 1)
                failed = 1;
            running = t->key;
        } else if (tag == TAG('D', 'S', 'R', 'C')) {
            unsigned i, off = 0, fixed;
            failed = 1;
            if (size > 0xc && fread(&t->count, 4, 1, f) == 1 && t->count) {
                fixed = t->count * (wide ? 10 : 6);
                logLevel(5, "Load table: n data %i\n", t->count);
                if (fixed <= size - 0xc) {
                    t->pool = (char *)memCalloc(1, (size - 0xc) - fixed);
                    t->items = (CRSITEM *)memCalloc(t->count, sizeof(CRSITEM));
                    if (!t->pool || !t->items) {
                        logLevel(5, "Table items malloc failed\n");
                    } else {
                        failed = 0;
                        for (i = 0; i < t->count && !failed; i++) {
                            unsigned short len;
                            unsigned k;
                            if (fread(&t->items[i].id, 4, 1, f) != 1 || (wide && fread(&t->items[i].id2, 4, 1, f) != 1) ||
                                fread(&len, 2, 1, f) != 1)
                                break;
                            t->items[i].str = t->pool + off;
                            if (fread(t->items[i].str, 1, len, f) < len) {
                                failed = 1;
                                logLevel(5, "Table items reader %i failed\n", i);
                            }
                            for (k = 0; k < len; k++) {
                                t->items[i].str[k] ^= (char)running;
                                running += t->step;
                            }
                            if (!len || t->items[i].str[len - 1])
                                failed = 1;
                            off += len;
                        }
                    }
                }
            }
        } else if (tag == TAG('H', 'S', 'R', 'C')) {
            if (size < 0xc || fread(&t->version, 4, 1, f) != 1)
                failed = 1;
            wide = (t->version & 0xffff0000) != 0x10000;
        } else if (tag == TAG('L', 'S', 'R', 'C')) {
            unsigned n = size - 8, k;
            if (size <= 8 || size >= 0x49 || fread(t->name, 1, n, f) != n)
                failed = 1;
            for (k = 0; k < n && k < sizeof(t->name); k++) {
                t->name[k] ^= (char)running;
                running += t->step;
            }
            if (!failed && t->name[n - 1])
                failed = 1;
        } else {
            failed = 1;
        }
        logLevel(5, "Load table: entry passed %i\n", failed);
        if (fseek(f, start + size, SEEK_SET) || failed)
            break;
    }
    return !failed && t->version && t->name[0] && t->count;
}

/* @ 0x401d50 */
static int __cdecl crsCompare(const void *a, const void *b)
{
    const CRSITEM *x = (const CRSITEM *)a, *y = (const CRSITEM *)b;
    if (x->id != y->id)
        return (int)(x->id - y->id);
    return (int)(x->id2 - y->id2);
}

static void __stdcall crsFreeTable(CRSTABLE *t)
{
    if (t) {
        memFree(t->pool);
        memFree(t->items);
        memFree(t);
    }
}

/* @ 0x401410  (the original closes the file in the reader and again here; one fclose is enough) */
static CRSTABLE *__stdcall crsLoadTable(const char *path)
{
    CRSTABLE *t;
    FILE *f;
    if (!path)
        return NULL;
    t = (CRSTABLE *)memCalloc(1, sizeof(CRSTABLE));
    if (!t) {
        logLevel(5, "Table malloc failed\n");
        return NULL;
    }
    logLevel(5, "Loading table %s...\n", path);
    f = modsFopen(path, "rb");              /* modern: a mod's table first (modfs.c; NULL without mods) */
    if (f && !crsReadTable(t, f)) {         /* modern: a mod's table that can't be read: the game's own */
        fclose(f);
        crsFreeTable(t);
        logErr("Mods: the mod's %s can't be read as a language table; the game's own file is used", path);
        if (!(t = (CRSTABLE *)memCalloc(1, sizeof(CRSTABLE))))
            return NULL;
        f = NULL;
    } else if (f)
        goto read;
    f = fopen(path, "rb");
    if (!f) {
        memFree(t);
        logLevel(5, "Error opening table %s...\n", path);
        return NULL;
    }
    if (!crsReadTable(t, f)) {
        fclose(f);
        crsFreeTable(t);
        return NULL;
    }
read:
    fclose(f);
    qsort(t->items, t->count, sizeof(CRSITEM), crsCompare);
    return t;
}

/* @ 0x401510 */
int __stdcall crsGetString(void *table, unsigned id, char *out, int size)
{
    CRSTABLE *t = table ? (CRSTABLE *)table : s_table;
    CRSITEM key, *it;
    int len;
    if (!t || !out || size <= 0)
        return 0;
    key.id = id;
    key.id2 = 0;
    key.str = NULL;
    it = (CRSITEM *)bsearch(&key, t->items, t->count, sizeof(CRSITEM), crsCompare);
    if (!it)
        return 0;
    len = (int)strlen(it->str) + 1;
    if (size < len) {
        strncpy(out, it->str, size);
        out[size - 1] = 0;
        return len;
    }
    memcpy(out, it->str, len);
    return len;
}

/* CRSGame20.dll crsConvertPtr (0x10001440): a string id (below 0x10000) of the game's table as its text, "???"
 * when missing; anything else is a text already */
const char *__stdcall crsConvertPtr(UINT_PTR idOrText)
{
    CRSITEM key, *it;
    if (idOrText & ~(UINT_PTR)0xffff)
        return (const char *)idOrText;
    if (!s_table)
        return "???";
    key.id = (unsigned)idOrText;
    key.id2 = 0;
    key.str = NULL;
    it = (CRSITEM *)bsearch(&key, s_table->items, s_table->count, sizeof(CRSITEM), crsCompare);
    return it ? it->str : "???";
}

char g_langDir[MAX_PATH];           /* 0x148fa3c */
char g_langName[MAX_PATH];          /* 0x148fb40 */
static char s_tablePath[MAX_PATH];  /* rebuild only: the table's file (the mods' live reload) */
static CRSTABLE *s_oldTables[32];   /* rebuild only: tables replaced by a live reload, kept (texts may point in) */
static int s_nOld;

/* rebuild only (the mods' live reload, src\modern\modreload.c): the game's language table read again from the
 * same file (a mod's now, or the game's own again). The old table stays in memory: the menus' widgets copy their
 * texts, but some callers keep crsConvertPtr's pointers. The language's folder name (string 2) is not changed
 * (the fonts' and textures' folders were chosen by it at the start); a different one is logged. 1: read */
int crsReloadLanguage(void)
{
    char name[MAX_PATH];
    CRSTABLE *t;
    if (!s_tablePath[0] || !(t = crsLoadTable(s_tablePath)))
        return 0;
    if (s_table && s_nOld < (int)(sizeof(s_oldTables) / sizeof(s_oldTables[0])))
        s_oldTables[s_nOld++] = s_table;    /* (beyond 32 reloads the oldest is simply not freed) */
    s_table = t;
    if (crsGetString(s_table, 2, name, MAX_PATH) >= 2 && _stricmp(name, g_langName))
        logMsg("Language: the reloaded table names the folder %s; %s stays until a restart", name, g_langName);
    logMsg("Language: %s read again (%u strings)", s_tablePath, t->count);
    return 1;
}

/* Interim for gmcInitLanguage / CRSGameInitLang: the language name from
 * HKCU\Software\CREAT Studio\SmashCars\Language (default English), then Language\Game\<name>.tbl.
 * Modern: RcCarsRe.ini [General] Language (modern.c; default english) names the table instead of the registry
 * (nothing is written: neither the registry nor RCCars.crs); Language=auto leaves g_modern.language empty and the
 * registry decides as before. */
int crsLoadLanguage(void)
{
    char lang[64] = "English", path[MAX_PATH];
#ifdef _WIN32
    HKEY key;
#endif
    if (g_modern.language[0]) {
        lstrcpynA(lang, g_modern.language, sizeof(lang));
        logMsg("Language %s from RcCarsRe.ini [General] Language (the registry's choice is not read)", lang);
    }
#ifdef _WIN32                           /* (Linux: no registry; Language=auto gives English there) */
    else if (RegOpenKeyExA(HKEY_CURRENT_USER, "Software\\CREAT Studio\\SmashCars", 0, KEY_READ, &key) ==
               ERROR_SUCCESS) {
        DWORD type, size = sizeof(lang) - 1;
        char buf[64];
        if (RegQueryValueExA(key, "Language", NULL, &type, (BYTE *)buf, &size) == ERROR_SUCCESS && type == REG_SZ) {
            int n = 0;
            buf[size < sizeof(buf) ? size : sizeof(buf) - 1] = 0;
            while (buf[n] && buf[n] != ' ' && buf[n] != '\t')
                n++;
            if (n) {
                memcpy(lang, buf, n);
                lang[n] = 0;
            }
        }
        RegCloseKey(key);
    }
#endif
    _snprintf(path, sizeof(path), "%sLanguage\\Game\\%s.tbl", g_sysDir, lang);
    path[sizeof(path) - 1] = 0;
    if (platFileAttr(path) == PLAT_ATTR_NONE && !modsExists(path) && _stricmp(lang, "English")) {
        /* modern: the Steam release has only English, while the registry may still name a language of the
         * Hungarian / Russian DVD release */
        logMsg("Language %s not installed here, using English", lang);
        lstrcpynA(lang, "English", sizeof(lang));
        _snprintf(path, sizeof(path), "%sLanguage\\Game\\%s.tbl", g_sysDir, lang);
        path[sizeof(path) - 1] = 0;
    }
    s_table = crsLoadTable(path);
    lstrcpynA(s_tablePath, path, sizeof(s_tablePath));
    logMsg("Default language: %s (%s)", lang, s_table ? "loaded" : "not found");
    /* 0x4899d0: the language's folder name is string 2 of its table */
    _snprintf(g_langDir, MAX_PATH, "%sLanguage", g_sysDir);
    g_langDir[MAX_PATH - 1] = 0;
    if (crsGetString(s_table, 2, g_langName, MAX_PATH) < 2)
        lstrcpyA(g_langName, "English");
    return s_table != NULL;
}

/* rebuild only: the code page of the language's texts and of its Smash fonts' letters (Language\<folder>\Smash*.dat:
 * the Russian pages hold the Cyrillic letters at their code page 1251 places, the Hungarian ones the accented
 * letters at 1250's) - 1251 for the Cyrillic languages (Russian; a Bulgarian / Ukrainian / ... table of the players),
 * 1250 for the Central European ones (Hungarian, Polish, ...), else 1252 */
static unsigned tableCodePage(void);

unsigned langCodePage(void)
{
    static const char *const cyrillic[] = {"Rus", "Bul", "Ukr", "Bel", "Mac", "Kaz", NULL};
    static const char *const central[] = {"Hun", "Pol", "Cze", "Slov", "Cro", "Rom", "Alb", NULL};
    int i;
    for (i = 0; cyrillic[i]; i++)
        if (!_strnicmp(g_langName, cyrillic[i], strlen(cyrillic[i])))
            return 1251;
    for (i = 0; central[i]; i++)
        if (!_strnicmp(g_langName, central[i], strlen(central[i])))
            return 1250;
    return tableCodePage();
}

/* a language whose name says nothing: a translation is often put into the English table (GitHub issue 4, a Czech game).
 * Its letters tell: a text half made of bytes from 0xc0 on is Cyrillic; one with both 0xf8 and 0xec again and again is
 * Czech in 1250 (in 1252 those are the Danish and the Italian letter, which no one language has) */
static unsigned tableCodePage(void)
{
    static const CRSTABLE *of;
    static unsigned cp = 1252;
    unsigned i, n = 0, high = 0, r = 0, e = 0;
    if (of == s_table)
        return cp;
    of = s_table;
    cp = 1252;
    for (i = 0; s_table && i < s_table->count; i++) {
        const unsigned char *s = (const unsigned char *)s_table->items[i].str;
        for (; s && *s; s++)
            if (*s > 0x40) {
                n++;
                high += *s >= 0xc0;
                r += *s == 0xf8;
                e += *s == 0xec;
            }
    }
    if (n && high * 2 > n)
        cp = 1251;
    else if (r >= 8 && e >= 8)
        cp = 1250;
    if (cp != 1252)
        logMsg("Language: the letters of %s are code page %u's", g_langName, cp);
    return cp;
}

/* rebuild only: a typed character (a Unicode code point, from the window's WM_CHAR taken as Unicode, gmwin.c, or
 * SDL's text input, plat_sdl.c) as the byte the game's edit fields and chat lines store: the game language's code
 * page (its fonts' letters); when that has no such letter, the system's ANSI code page (what the ANSI window was
 * given before, so nothing that worked is lost); -1 when neither has it (the character is dropped) */
int langCharFromUnicode(unsigned cp)
{
    char u[8], out[8];
    if (cp < 0x80)
        return (int)cp;
    if (cp > 0x10ffff || (cp >= 0xd800 && cp < 0xe000))
        return -1;                  /* (a lone surrogate: the letters outside the BMP have no code page byte) */
    if (cp < 0x800) {
        u[0] = (char)(0xc0 | cp >> 6), u[1] = (char)(0x80 | (cp & 0x3f)), u[2] = 0;
    } else if (cp < 0x10000) {
        u[0] = (char)(0xe0 | cp >> 12), u[1] = (char)(0x80 | (cp >> 6 & 0x3f)), u[2] = (char)(0x80 | (cp & 0x3f));
        u[3] = 0;
    } else
        return -1;
    if (platUtf8ToCp(langCodePage(), u, out, sizeof(out)) == 2 && out[0] != '?')
        return (unsigned char)out[0];
#ifdef _WIN32
    if (platUtf8ToCp(0 /* CP_ACP */, u, out, sizeof(out)) == 2 && out[0] != '?')
        return (unsigned char)out[0];
#endif
    return -1;
}

/* rebuild only (the Discord presence's texts in another language than the game's): Language\Game\<lang>.tbl as a
 * table of its own for crsGetString, NULL when that language is not installed; crsFreeGameTable frees it */
void *crsLoadGameTable(const char *lang)
{
    char path[MAX_PATH];
    if (!lang || !lang[0])
        return NULL;
    _snprintf(path, sizeof(path), "%sLanguage\\Game\\%s.tbl", g_sysDir, lang);
    path[sizeof(path) - 1] = 0;
    if (platFileAttr(path) == PLAT_ATTR_NONE && !modsExists(path))
        return NULL;
    return crsLoadTable(path);
}

void crsFreeGameTable(void *table)
{
    if (table && table != s_table)
        crsFreeTable((CRSTABLE *)table);
}
