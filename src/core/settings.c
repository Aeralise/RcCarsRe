/* The slider files of the Settings folder: the configuration variables of group 3 that the game reads with
 * 0x404770(3, section, key, &int) / 0x404950(3, section, key, &float).
 *
 * The original (0x487960, startup step 22 _GM_INIT_SLIDERS; research\reimpl\settings_crs_overlay.md, F-S01 .. F-S03):
 * every Settings path is scanned for *.ini first and then for *.crs (0x487c70); a file is registered under its base
 * name = the section (0x487da0), and a .crs whose base name already has an .ini is skipped, so a section comes
 * from exactly one file: the .ini, or the .crs when there is no .ini of that name (14 shipped sections, e.g.
 * WheelsVisual, Sky, surf_*). CRSGame20.dll's CRSSettingsRead (0x10004e50) reads the file by its extension:
 *   .ini (text):   Key "name" / Explain .. / Mask spline|float / Values min max value / FValues fmin fmax
 *   .crs (binary, 0x10005200): chunks {u16 tag, u32 end offset}: root 0x5210 {float version (dropped); per slider
 *                  0x0220 {0x4021 name (bytes ^ 0x25), 0x3023 min, 0x3024 max, 0x3025 value, 0x3027 spline (!= 0:
 *                  flags |= 2), 0x3028 flags |= v, 0x4026 explain, 0x5029 fmin, 0x502a fmax}}
 * 0x487960 then makes a variable per slider: an int one with the value, or for flag 1 ("Mask float") a float one
 * converted once (setSliderFloat below); spline sliders (flag 2) get no variable.
 *
 * Interim: a section's file is loaded on its first use instead of all at startup (the same file is chosen: the
 * .ini, else the .crs; both through tioLoadFile, so the Steam RCCars.pack works); only the first Settings path
 * and no sub-folders; no .bak fallback for an unreadable .ini; the DLL's limit of 50 sliders a file is not kept
 * (SET_KEYS); setGetFloat on an int slider gives (float)value where 0x404950 fails, and setGetInt on a float slider
 * gives the slider's int where 0x404770 gives the float's bits (no reader of the shipped data depends on either). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"
#include "settings.h"

#define SET_SECTIONS 160            /* the shipped data has 152 sections */
#define SET_KEYS 128

typedef struct SETKEY {             /* the parts of the DLL's 0x15c-byte slider that are used */
    char name[0x40];                /* +0x08 */
    int flags;                      /* +0x04 1 "Mask float", 2 "Mask spline" */
    int min, max, value;            /* +0x48 / +0x4c / +0x50 */
    float fmin, fmax;               /* +0x54 / +0x58 */
    float fvalue;                   /* the group-3 float variable's value (0x487960) */
} SETKEY;

typedef struct SETSECTION {
    char name[48];
    int count;
    SETKEY *keys;
} SETSECTION;

static SETSECTION s_sect[SET_SECTIONS];
static int s_nSect;

/* the quoted or plain word after s */
static const char *word(const char *s, char *out, int size)
{
    int n = 0;
    while (*s == ' ' || *s == '\t')
        s++;
    if (*s == '"') {
        s++;
        while (*s && *s != '"' && *s != '\n') {
            if (n < size - 1)
                out[n++] = *s;
            s++;
        }
        if (*s == '"')
            s++;
    } else {
        while (*s && *s != ' ' && *s != '\t' && *s != '\r' && *s != '\n') {
            if (n < size - 1)
                out[n++] = *s;
            s++;
        }
    }
    out[n] = 0;
    return s;
}

/* the text parser of CRSGame20.dll 0x10004e50 (the keywords used by the game's variables) */
static void parseIni(SETSECTION *sec, const char *buf)
{
    SETKEY *k = NULL;
    const char *p;
    char w[64];
    for (p = buf; *p;) {
        const char *line = p;
        while (*p && *p != '\n')
            p++;
        if (*p)
            p++;
        line = word(line, w, sizeof(w));
        if (!_stricmp(w, "Key")) {
            if (sec->count >= SET_KEYS) {
                k = NULL;
                continue;
            }
            k = &sec->keys[sec->count++];
            word(line, k->name, sizeof(k->name));
        } else if (!k) {
            continue;
        } else if (!_stricmp(w, "Mask")) {
            word(line, w, sizeof(w));
            if (!_stricmp(w, "spline"))
                k->flags |= 2;
            else if (!_stricmp(w, "float"))
                k->flags |= 1;
        } else if (!_stricmp(w, "Values")) {
            char a[16], b[16], v[16];
            line = word(line, a, sizeof(a));
            line = word(line, b, sizeof(b));
            word(line, v, sizeof(v));
            k->min = atoi(a);
            k->max = atoi(b);
            k->value = atoi(v);
        } else if (!_stricmp(w, "FValues")) {
            char a[24], b[24];
            line = word(line, a, sizeof(a));
            word(line, b, sizeof(b));
            k->fmin = (float)atof(a);
            k->fmax = (float)atof(b);
        }
    }
}

/* @ CRSGame20.dll 0x10005200  the binary slider file; 0 when its root is not 0x5210 */
static int parseCrs(SETSECTION *sec, const unsigned char *d, unsigned size)
{
    unsigned p, rootEnd;
    if (size < 10 || *(const unsigned short *)d != 0x5210)
        return 0;
    rootEnd = *(const unsigned *)(d + 2);
    if (rootEnd > size)
        rootEnd = size;
    p = 6 + 4;                                  /* the header and the version float (read and dropped) */
    while (p + 6 <= rootEnd) {
        unsigned short tag = *(const unsigned short *)(d + p);
        unsigned end = *(const unsigned *)(d + p + 2), q;
        if (end <= p || end > rootEnd)
            break;
        if (tag == 0x0220 && sec->count < SET_KEYS) {
            SETKEY *k = &sec->keys[sec->count++];
            for (q = p + 6; q + 6 <= end;) {
                unsigned short t2 = *(const unsigned short *)(d + q);
                unsigned e2 = *(const unsigned *)(d + q + 2), s = q + 6, n;
                if (e2 <= q || e2 > end)
                    break;
                switch (t2) {
                case 0x4021:                    /* the name, every byte ^ 0x25 up to the terminator */
                    for (n = 0; s + n < e2 && d[s + n] && n < sizeof(k->name) - 1; n++)
                        k->name[n] = (char)(d[s + n] ^ 0x25);
                    k->name[n] = 0;
                    break;
                case 0x3023:
                    if (s + 4 <= e2) k->min = *(const int *)(d + s);
                    break;
                case 0x3024:
                    if (s + 4 <= e2) k->max = *(const int *)(d + s);
                    break;
                case 0x3025:
                    if (s + 4 <= e2) k->value = *(const int *)(d + s);
                    break;
                case 0x3027:
                    if (s + 4 <= e2 && *(const int *)(d + s)) k->flags |= 2;
                    break;
                case 0x3028:
                    if (s + 4 <= e2) k->flags |= *(const int *)(d + s);
                    break;
                case 0x5029:
                    if (s + 4 <= e2) k->fmin = *(const float *)(d + s);
                    break;
                case 0x502a:
                    if (s + 4 <= e2) k->fmax = *(const float *)(d + s);
                    break;
                }                               /* 0x4026 explain and unknown chunks are skipped */
                q = e2;
            }
        }
        p = end;
    }
    return 1;
}

static SETSECTION *load(const char *section)
{
    SETSECTION *sec;
    char path[MAX_PATH];
    const char *dir = pathGet("Settings", 0, 0);
    unsigned char *buf;
    unsigned size = 0;
    int i, crs = 0;
    for (i = 0; i < s_nSect; i++)
        if (!_stricmp(s_sect[i].name, section))
            return &s_sect[i];
    if (s_nSect >= SET_SECTIONS)
        return NULL;
    sec = &s_sect[s_nSect++];
    lstrcpynA(sec->name, section, sizeof(sec->name));
    _snprintf(path, sizeof(path), "%s\\%s.ini", dir ? dir : ".\\Settings", section);
    path[sizeof(path) - 1] = 0;
    buf = (unsigned char *)tioLoadFile(path, &size);
    if (!buf) {                                 /* no .ini of this name: the .crs (0x487c70 pass 0) */
        _snprintf(path, sizeof(path), "%s\\%s.crs", dir ? dir : ".\\Settings", section);
        path[sizeof(path) - 1] = 0;
        buf = (unsigned char *)tioLoadFile(path, &size);
        crs = 1;
    }
    if (!buf) {
        logLevel(5, "settings: no %s.ini / .crs in %s\n", section, dir ? dir : ".\\Settings");
        return sec;
    }
    sec->keys = (SETKEY *)memCalloc(SET_KEYS, sizeof(SETKEY));
    if (sec->keys) {
        if (!crs)
            parseIni(sec, (const char *)buf);
        else if (!parseCrs(sec, buf, size))
            logLevel(2, "settings: %s is not a slider file\n", path);
        else
            logLevel(5, "settings: section %s from %s (%i sliders)\n", section, path, sec->count);
        for (i = 0; i < sec->count; i++) {      /* 0x487960: the float variables' values */
            SETKEY *k = &sec->keys[i];
            if ((k->flags & 3) == 1)
                k->fvalue = setSliderFloat(k->min, k->max, k->value, k->fmin, k->fmax);
        }
    }
    memFree(buf);
    return sec;
}

/* the section's variable of a key (0x404be0 in group 3): spline sliders have none. A file that has a key twice
 * (car_trace.ini "maxLen", dlgFINISH.ini "tableBonusX0", dlgWAITPLAYERS_CARSETUP.ini "chat*") gives one variable:
 * 0x487960 walks the file's sliders in order and 0x4043a0 / 0x404480 find or create the variable by name
 * (0x404be0), so the last slider's value stays. */
static const SETKEY *findKey(const char *section, const char *key)
{
    SETSECTION *sec = load(section);
    const SETKEY *found = NULL;
    int i;
    for (i = 0; sec && i < sec->count; i++)
        if (!(sec->keys[i].flags & 2) && !_stricmp(sec->keys[i].name, key))
            found = &sec->keys[i];
    return found;
}

/* 0x404b90(3, section): the section exists (a slider file of that name was read) */
int setHasSection(const char *section)
{
    SETSECTION *sec = load(section);
    return sec && sec->keys != NULL;
}

/* 0x404770(3, section, key, &out): 1 and the value, 0 when there is no such key */
int setGetInt(const char *section, const char *key, int *out)
{
    const SETKEY *k = findKey(section, key);
    if (!k)
        return 0;
    *out = k->value;
    return 1;
}

/* 0x404950(3, section, key, &out): a float slider's value in its FValues range (interim: an integer one as it is) */
int setGetFloat(const char *section, const char *key, float *out)
{
    const SETKEY *k = findKey(section, key);
    if (!k)
        return 0;
    *out = (k->flags & 1) ? k->fvalue : (float)k->value;
    return 1;
}

void setTerm(void)
{
    int i;
    for (i = 0; i < s_nSect; i++)
        memFree(s_sect[i].keys);
    memset(s_sect, 0, sizeof(s_sect));
    s_nSect = 0;
}
