/* Interim reader for the tio "Section Keys" text format of Scripts\*.ini (intro.ini, intro1.ini, ...):
 *     Section Keys "NAME"
 *      key(type) = value[, value ...]
 *     End
 * with // comments. Stands in for the tio parser behind 0x43ca90 / 0x43cb30 / 0x43cb90 until that is
 * reconstructed; the getters keep the original return convention (-1 = not found). "#define NAME value" lines
 * give the integer keys their symbolic values (ailayouts.ini). */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"

#define INI_MAX 1024

typedef struct INIKEY {
    char sect[48];
    char key[48];
    char val[256];
} INIKEY;

#define INI_DEFS 64

struct INIFILE {
    int count;
    INIKEY keys[INI_MAX];
    int nDefs;                      /* "#define NAME value" lines (ailayouts.ini: OVERKILL 0, DOC 3, HARD 4, ...) */
    char defName[INI_DEFS][32];
    char defVal[INI_DEFS][32];
};

static char *skipws(char *s)
{
    while (*s == ' ' || *s == '\t')
        s++;
    return s;
}

/* the next text line of buf (a pack or a disk file, through tio) */
static int nextLine(const char **p, char *line, int size)
{
    int n = 0;
    if (!**p)
        return 0;
    while (**p && **p != '\n') {
        if (n < size - 1)
            line[n++] = **p;
        (*p)++;
    }
    if (**p == '\n')
        (*p)++;
    line[n] = 0;
    return 1;
}

static INIFILE *iniParse(const char *p);

INIFILE *iniOpen(const char *path)
{
    char *buf = (char *)tioLoadFile(path, NULL);
    INIFILE *ini;
    if (!buf)
        return NULL;
    ini = iniParse(buf);
    memFree(buf);
    return ini;
}

/* a script's text in memory (interim for 0x437910 -> scrpConvert on an object's SCRI text); free() it */
INIFILE *iniOpenText(const char *text)
{
    return text ? iniParse(text) : NULL;
}

static INIFILE *iniParse(const char *p)
{
    INIFILE *ini;
    char line[512], sect[48] = "";
    ini = (INIFILE *)calloc(1, sizeof(INIFILE));
    while (ini && nextLine(&p, line, sizeof(line))) {
        char *s = skipws(line), *c = strstr(s, "//"), *e;
        if (c)
            *c = 0;
        for (e = s + strlen(s); e > s && (e[-1] == '\r' || e[-1] == '\n' || e[-1] == ' ' || e[-1] == '\t'); e--)
            e[-1] = 0;
        if (!*s)
            continue;
        if (!strncmp(s, "#define", 7) && ini->nDefs < INI_DEFS) {
            char name[32], val[32];
            if (sscanf(s + 7, "%31s %31s", name, val) == 2) {
                lstrcpynA(ini->defName[ini->nDefs], name, 32);
                lstrcpynA(ini->defVal[ini->nDefs], val, 32);
                ini->nDefs++;
            }
            continue;
        }
        if (!_strnicmp(s, "Section", 7)) {
            char *q = strchr(s, '"'), *q2 = q ? strchr(q + 1, '"') : NULL;
            if (q && q2) {
                *q2 = 0;
                lstrcpynA(sect, q + 1, sizeof(sect));
            }
        } else if (!_stricmp(s, "End")) {
            sect[0] = 0;
        } else if (sect[0] && ini->count < INI_MAX) {
            INIKEY *k = &ini->keys[ini->count];
            char *eq = strchr(s, '='), *n = s;
            int len = 0;
            if (!eq)
                continue;
            while (*n && *n != '(' && *n != ' ' && *n != '\t' && *n != '=' && len < (int)sizeof(k->key) - 1)
                k->key[len++] = *n++;
            k->key[len] = 0;
            lstrcpynA(k->sect, sect, sizeof(k->sect));
            lstrcpynA(k->val, skipws(eq + 1), sizeof(k->val));
            ini->count++;
        }
    }
    return ini;
}

static const char *lookup(INIFILE *f, const char *sect, const char *key)
{
    int i;
    if (!f)
        return NULL;
    for (i = 0; i < f->count; i++)
        if (!_stricmp(f->keys[i].sect, sect) && !_stricmp(f->keys[i].key, key))
            return f->keys[i].val;
    return NULL;
}

int iniGetString(INIFILE *f, const char *sect, const char *key, int size, char *out)
{
    const char *v = lookup(f, sect, key);
    int n = 0;
    if (!v)
        return -1;
    if (*v == '"')
        v++;
    while (v[n] && v[n] != '"' && n < size - 1) {
        out[n] = v[n];
        n++;
    }
    out[n] = 0;
    return n;
}

/* an integer value: numbers and #define'd names, summed when joined by '+' ("EASY + NORMAL + HARD" = 7 in
 * ailayouts.ini, the AI<n>Races masks). Interim: the original's tio stream evaluates the expression when it reads
 * the file (its preprocessor 0x4213e0 / 0x421950 resolves the constants); a sum of names and numbers is the only
 * expression the shipped scripts use. Before this the first name alone was taken (EASY + NORMAL + HARD read as 1),
 * which left out every AI whose mask lists more than one race type. */
static int intValue(const INIFILE *f, const char *v)
{
    int sum = 0, i, n;
    for (;;) {
        char *end;
        while (*v == ' ' || *v == '\t')
            v++;
        for (i = 0; i < f->nDefs; i++) {    /* a defined name stands for its value */
            n = (int)strlen(f->defName[i]);
            if (!strncmp(v, f->defName[i], (size_t)n) && !isalnum((unsigned char)v[n]) && v[n] != '_')
                break;
        }
        if (i < f->nDefs) {
            sum += atoi(f->defVal[i]);
            v += n;
        } else {
            sum += (int)strtol(v, &end, 10);
            if (end == v)
                break;
            v = end;
        }
        while (*v == ' ' || *v == '\t')
            v++;
        if (*v != '+')
            break;
        v++;
    }
    return sum;
}

int iniGetInt(INIFILE *f, const char *sect, const char *key, int *out)
{
    const char *v = lookup(f, sect, key);
    if (!v)
        return -1;
    *out = intValue(f, v);
    return 1;
}

int iniGetFloats(INIFILE *f, const char *sect, const char *key, int n, float *out)
{
    const char *v = lookup(f, sect, key);
    int i;
    if (!v)
        return -1;
    for (i = 0; i < n; i++) {
        char *end;
        out[i] = (float)strtod(v, &end);
        if (end == v)
            return -1;
        v = end;
        while (*v == ' ' || *v == '\t' || *v == ',')
            v++;
    }
    return n;
}
