/* Interim configuration store.
 * The original keeps configuration variables in the crss/tio variable lists (0x404310 - 0x404ee0), filled from
 * RCCars.crs (0x488b80) and config.gm (0x4885b0). Until those are reconstructed this file reads both formats into
 * one flat table and answers the lookups the startup needs. Names compare case-insensitively.
 *
 * RCCars.crs records all start with "CSRC":
 *   header   u16 0, u16 version, u32 n, char[n] title, u32 n, char[n] comment, u16 sections, u16 0, u32 0
 *   section  u32 n, char[n] name, u16 keys, u16 0, u32 0              (followed by its keys)
 *   key      u32 n, char[n] name, u16 type, u16 len, u32 capacity, data[len], u32 0
 *            type 1 = dword, 2 = string, 3 = binary
 */
#include <ctype.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "plat.h"
#include "gmp.h"
#include "mem.h"
#include "tio.h"
#include "modfs.h"
#include "crsfile.h"
#include "saves.h"

#define CFG_MAX 1024

typedef struct CFGVAR {
    char section[32];
    char name[48];
    int type;                       /* 1 dword, 2 string, 3 binary */
    int value;
    int len;                        /* type 3: the data's bytes (in str) */
    char str[256];
} CFGVAR;

static CFGVAR s_vars[CFG_MAX];
static int s_count;
int g_cfgDebugLevel;                 /* 0x147d598 */

/* the path table (0x148fa2c, 0x148 bytes per entry, count 0x148f924): the <kind>Path lines of config.gm.
 * The original also keeps a platform per entry (the Preferences line, "All" by default). */
typedef struct CFGPATH {
    char kind[32];                  /* +0x20 */
    char path[MAX_PATH];            /* +0x40 expanded */
    int quality;                    /* +0x144 TexturePath only, after a comma */
} CFGPATH;

#define PATH_MAX_ENTRIES 64
static CFGPATH s_paths[PATH_MAX_ENTRIES];
static int s_nPaths;

static CFGVAR *find(const char *section, const char *name)
{
    int i;
    for (i = 0; i < s_count; i++)
        if (!_stricmp(s_vars[i].section, section ? section : "") && !_stricmp(s_vars[i].name, name))
            return &s_vars[i];
    return NULL;
}

static CFGVAR *add(const char *section, const char *name)
{
    CFGVAR *v = find(section, name);
    if (!v && s_count < CFG_MAX) {
        v = &s_vars[s_count++];
        memset(v, 0, sizeof(*v));
        lstrcpynA(v->section, section ? section : "", sizeof(v->section));
        lstrcpynA(v->name, name, sizeof(v->name));
    }
    return v;
}

/* RCCars.crs's variables live in their own document (src\core\crsfile.c). The flat table above holds the rest
 * (config.gm). The pause menu's sections belong to the document even if the original file omitted them. */
static CRSDOC *s_crs;               /* the configuration table 0x584e50 */
static char s_crsPath[MAX_PATH];    /* 0x148f710: where it is written (rebuild: <exe dir>\Saves\RCCars.crs) */

static CRSVAR *crsFind(const char *section, const char *name, int create)
{
    if (!s_crs || !section)
        return NULL;
    if (create && !crsSection(s_crs, section, 0) && _stricmp(section, "Input") && _stricmp(section, "Video") &&
        _stricmp(section, "Cockpit") && _stricmp(section, "Sound"))
        return NULL;
    return crsVar(s_crs, section, name, create);
}

static int crsInt(const CRSVAR *v)
{
    if (v->type == 2)
        return v->data ? atoi((const char *)v->data) : 0;
    if (!v->data || (v->type != 1 && v->type != 4))
        return 0;
    return v->data[0] | v->data[1] << 8 | v->data[2] << 16 | v->data[3] << 24;
}

int cfgGetInt(const char *section, const char *name, int *out)
{
    CRSVAR *c = crsFind(section, name, 0);
    CFGVAR *v;
    if (c) {
        *out = crsInt(c);
        return 1;
    }
    if (!(v = find(section, name)))
        return 0;
    *out = v->type == 2 ? atoi(v->str) : v->value;
    return 1;
}

/* @ 0x4049d0  set a dword variable (the original also calls the variable's change procedure, and reports an
 * unknown one; the interim store has no registered variables, so a missing one is added) */
int cfgSetInt(const char *section, const char *name, int value)
{
    CRSVAR *c = crsFind(section, name, 1);
    CFGVAR *v;
    if (c)
        return crsSetData(c, 1, &value, 4);
    if (!(v = add(section, name)))
        return 0;
    v->type = 1;
    v->value = value;
    return 1;
}

/* @ 0x404a30  set a string variable (as cfgSetInt: the interim store adds a missing one) */
int cfgSetStr(const char *section, const char *name, const char *value)
{
    CRSVAR *c;
    CFGVAR *v;
    if (!value)
        return 0;
    if ((c = crsFind(section, name, 1)) != NULL)
        return crsSetData(c, 2, value, (unsigned)strlen(value) + 1);
    if (!(v = add(section, name)))
        return 0;
    v->type = 2;
    lstrcpynA(v->str, value, sizeof(v->str));
    return 1;
}

/* @ 0x404890 (binary) / the crs's binary variables: set */
int cfgSetBin(const char *section, const char *name, const void *data, int size)
{
    CRSVAR *c = crsFind(section, name, 1);
    CFGVAR *v;
    if (c)
        return crsSetData(c, 3, data, (unsigned)size);
    if (!(v = add(section, name)) || size > (int)sizeof(v->str))
        return 0;
    v->type = 3;
    v->len = size;
    memcpy(v->str, data, (size_t)size);
    return 1;
}

int cfgGetStr(const char *section, const char *name, char *out, int size)
{
    CRSVAR *c = crsFind(section, name, 0);
    CFGVAR *v;
    if (c) {
        if (c->type == 2)
            lstrcpynA(out, c->data ? (const char *)c->data : "", size);
        else
            _snprintf(out, size, "%i", crsInt(c));
        return 1;
    }
    if (!(v = find(section, name)))
        return 0;
    if (v->type == 2)
        lstrcpynA(out, v->str, size);
    else
        _snprintf(out, size, "%i", v->value);
    return 1;
}

/* @ 0x404890  a binary variable: its bytes, *size in = the room, out = the bytes copied */
int cfgGetBin(const char *section, const char *name, void *out, int *size)
{
    CRSVAR *c = crsFind(section, name, 0);
    CFGVAR *v;
    int n;
    if (c) {
        if (c->type != 3 || !c->data)
            return 0;
        n = (int)c->size < *size ? (int)c->size : *size;
        memcpy(out, c->data, (size_t)n);
        *size = n;
        return 1;
    }
    if (!(v = find(section, name)) || v->type != 3)
        return 0;
    n = v->len < *size ? v->len : *size;
    memcpy(out, v->str, n);
    *size = n;
    return 1;
}

/* @ 0x488d60 -> 0x403f40  gmcWriteConfigCRS: the configuration written in the original's format, the
 * file before it kept as .bak. Rebuild: always into the Saves folder (never the game's RCCars.crs). */
int cfgSaveCrs(void)
{
    char bak[MAX_PATH], tmp[MAX_PATH];
    unsigned char *d;
    unsigned n = 0;
    int ok;
    FILE *f;
    if (!s_crs || !s_crsPath[0] || !savesMayWrite(s_crsPath) || strlen(s_crsPath) + 4 >= MAX_PATH)
        return 0;
    if (!(d = crsWrite(s_crs, &n)))
        return 0;
    /* Finish the new file before replacing the settings the next launch will read. */
    _snprintf(tmp, sizeof(tmp), "%s.tmp", s_crsPath);
    if (!(f = fopen(tmp, "wb"))) {
        free(d);
        return 0;
    }
    ok = fwrite(d, 1, n, f) == n;
    if (fclose(f))
        ok = 0;
    free(d);
    if (ok) {
        _snprintf(bak, sizeof(bak), "%s.bak", s_crsPath);
        platCopyFile(s_crsPath, bak, 0);
    }
    if (!ok || !platMoveReplace(tmp, s_crsPath)) {
        platDeleteFile(tmp);
        return 0;
    }
    logLevel(2, "cfg: %s written (%u bytes)\n", s_crsPath, n);
    return 1;
}

/* @ 0x488b80  RCCars.crs. Rebuild (saves.c): <exe dir>\Saves\RCCars.crs when it is there, else the game's file
 * (only read); written into Saves on pause-menu changes and at exit (cfgSaveCrs) */
int cfgLoadCrs(const char *path)
{
    char saved[MAX_PATH];
    const char *from = path;
    unsigned char *d;
    long size;
    FILE *f;
    _snprintf(saved, sizeof(saved) - 1, "%s\\RCCars.crs", savesDir());
    saved[sizeof(saved) - 1] = 0;
    lstrcpynA(s_crsPath, saved, sizeof(s_crsPath));
    if (platFileAttr(saved) != PLAT_ATTR_NONE)
        from = saved;
    if (!(f = fopen(from, "rb"))) {
        /* A fresh install can start without either file. Never replace an unreadable or corrupt save. */
        if (from == saved || errno != ENOENT)
            return 0;
        crsFree(s_crs);
        s_crs = (CRSDOC *)calloc(1, sizeof(CRSDOC));
        return s_crs != NULL;
    }
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    d = (unsigned char *)malloc((size_t)size + 1);
    if (!d || fread(d, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(d);
        return 0;
    }
    fclose(f);
    crsFree(s_crs);
    s_crs = crsParse(d, (unsigned)size);
    free(d);
    if (!s_crs)
        return 0;
    logLevel(2, "cfg: configuration read from %s\n", from);
    return 1;
}

/* next token: quoted string or run of non-blanks; returns pointer past it */
static char *token(char *s, char *out, int size)
{
    int n = 0;
    while (*s == ' ' || *s == '\t' || *s == '=' || *s == ',')
        s++;
    if (*s == '"') {
        s++;
        while (*s && *s != '"') {
            if (n < size - 1)
                out[n++] = *s;
            s++;
        }
        if (*s == '"')
            s++;
    } else {
        while (*s && *s != ' ' && *s != '\t' && *s != '=' && *s != ',' && *s != '\r' && *s != '\n') {
            if (n < size - 1)
                out[n++] = *s;
            s++;
        }
    }
    out[n] = 0;
    return s;
}

static void setValue(CFGVAR *v, const char *val)
{
    char *end;
    unsigned long u = strtoul(val, &end, 0);
    if (*val && !*end && (isdigit((unsigned char)val[0]) || val[0] == '-')) {
        v->type = 1;
        v->value = val[0] == '-' ? atoi(val) : (int)u;
    } else {
        v->type = 2;
        lstrcpynA(v->str, val, sizeof(v->str));
    }
}

/* @ 0x488e10  ".\x" is relative to the configuration folder; a trailing separator is dropped */
void cfgExpandPath(const char *src, char *dst)
{
    size_t n;
    if (src[0] == '.' && (src[1] == '\\' || src[1] == '/'))
        _snprintf(dst, MAX_PATH, "%s%s", g_sysDir, src + 2);
    else
        lstrcpynA(dst, src, MAX_PATH);
    dst[MAX_PATH - 1] = 0;
    n = strlen(dst);
    if (n > 0 && (dst[n - 1] == '\\' || dst[n - 1] == '/'))
        dst[n - 1] = 0;
}

/* @ 0x4892b0 */
static void pathAdd(const char *kind, const char *dir, int quality)
{
    CFGPATH *p;
    if (s_nPaths >= PATH_MAX_ENTRIES)
        return;
    p = &s_paths[s_nPaths++];
    lstrcpynA(p->kind, kind, sizeof(p->kind));
    cfgExpandPath(dir, p->path);
    p->quality = quality;
}

/* @ 0x489590  the index-th folder of a kind with that quality (0 for all but the textures) */
const char *pathGet(const char *kind, int index, int quality)
{
    int i;
    for (i = 0; i < s_nPaths; i++)
        if (s_paths[i].quality == quality && !_stricmp(s_paths[i].kind, kind) && index-- == 0)
            return s_paths[i].path;
    return NULL;
}

/* the kinds of the keywords of 0x4885b0 (another <name> = "<dir>" line is a kind of its own name) */
static const char *pathKind(const char *key)
{
    static const char *const map[][2] = {{"Texturepath", "TXM"}, {"Soundpath", "Sound"}, {"TrackPath", "Track"},
                                         {"SettingsPath", "Settings"}, {"ScriptPath", "Script"},
                                         {"Splinepath", "Spline"}};
    int i;
    for (i = 0; i < 6; i++)
        if (!_stricmp(key, map[i][0]))
            return map[i][1];
    return key;
}

int cfgLoadGm(const char *path)
{
    FILE *f = modsFopen(path, "rt");        /* modern: a mod's Config.gm first (modfs.c; NULL without mods) */
    if (!f)
        f = fopen(path, "rt");
    char line[512], key[128], val[256];
    if (!f)
        return 0;
    while (fgets(line, sizeof(line), f)) {
        char *s = line;
        CFGVAR *v;
        while (*s == ' ' || *s == '\t')
            s++;
        if (*s == '#' || *s == '\r' || *s == '\n' || !*s)
            continue;
        s = token(s, key, sizeof(key));
        if (!_stricmp(key, "Set")) {
            s = token(s, key, sizeof(key));
            token(s, val, sizeof(val));
        } else {
            char *rest = token(s, val, sizeof(val));
            size_t n = strlen(key);
            if (!_stricmp(key, "Database"))         /* 0x4885b0 case 1: kind "DB" */
                pathAdd("DB", val, 0);
            if (n > 4 && !_stricmp(key + n - 4, "Path")) {
                int quality = 0;
                while (*rest == ' ' || *rest == '	')
                    rest++;
                if (*rest == ',' && !_stricmp(key, "Texturepath"))
                    quality = atoi(rest + 1);
                pathAdd(pathKind(key), val, quality);
            }
        }
        if (!key[0])
            continue;
        if (!_stricmp(key, "DebugLevel")) {         /* only raises the level (0x4885b0) */
            unsigned lv = (unsigned)atoi(val);
            if (lv > 0)
                g_cfgDebugLevel = 1;
            if (lv > (unsigned)g_logLevel)
                g_logLevel = (int)lv;
            continue;
        }
        if (!_stricmp(key, "PackFile")) {           /* 0x4885b0 case 2: the Steam release's RCCars.pack */
            char full[MAX_PATH];
            cfgExpandPath(val, full);
            if (!tioPackLoadRoot(full, "CREATSTUDIOGames"))
                logLevel(5, "Unable to load pack file %s\n", full);
        }
        v = find(NULL, key);
        if (v && strlen(key) > 4 && !_stricmp(key + strlen(key) - 4, "Path"))
            continue;                               /* repeated TexturePath / FacesPath: keep the first (interim) */
        v = add(NULL, key);
        if (v)
            setValue(v, val);
    }
    fclose(f);
    return 1;
}

int pathMake(const char *kind, const char *name, char *out)
{
    char key[64], dir[256];
    const char *d = dir;
    _snprintf(key, sizeof(key), "%sPath", kind);
    key[sizeof(key) - 1] = 0;
    if (!cfgGetStr(NULL, key, dir, sizeof(dir)))
        dir[0] = 0;
    if (d[0] == '.' && (d[1] == '\\' || d[1] == '/'))
        d += 2;
    if (d[0] && d[1] == ':')
        _snprintf(out, MAX_PATH, "%s\\%s", d, name);
    else if (d[0])
        _snprintf(out, MAX_PATH, "%s%s\\%s", g_sysDir, d, name);
    else
        _snprintf(out, MAX_PATH, "%s%s", g_sysDir, name);
    out[MAX_PATH - 1] = 0;
    return tioFileExists(out);          /* in a pack (Steam release) or on the disk */
}

int pathScript(const char *name, char *out)
{
    return pathMake("Script", name, out);
}

/* @ 0x488ab0  a script of the configuration folder (autoexec.gm, debug.gm): every line (the '#' comments and empty
 * lines skipped, tio's HRC style) goes to the command handlers ('&CMD' addresses, GMP_COMMAND) until one takes
 * it. Interim: the file is read whole (from a pack or the disk) instead of through tio's text lines. */
int gmRunScript(const char *name)
{
    char path[MAX_PATH], line[0x400];
    char *buf, *p, *e;
    int n;
    _snprintf(path, sizeof(path), "%s%s", g_sysDir, name);
    path[sizeof(path) - 1] = 0;
    if (!(buf = (char *)tioLoadFile(path, NULL)))
        return 0;
    for (p = buf; *p; p = *e ? e + 1 : e) {
        for (e = p; *e && *e != '\n'; e++)
            ;
        while (p < e && isspace((unsigned char)*p))
            p++;
        n = (int)(e - p);
        while (n > 0 && isspace((unsigned char)p[n - 1]))
            n--;
        if (!n || *p == '#')
            continue;
        if (n >= (int)sizeof(line))
            n = (int)sizeof(line) - 1;
        memcpy(line, p, (size_t)n);
        line[n] = 0;
        if (gmpBroadcastId(GMP_ID_CMD, GMP_COMMAND, line, GMPB_STOP))
            logMsg("Unknown command %s", line);
    }
    memFree(buf);
    return 1;
}
