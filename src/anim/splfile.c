/* Spline files and the engine's spline table: `_GM_INIT_SPLINES` (0x487f70) lists every `.spl` (text,
 * r3dSplImportTxt 0x415ae0) and `.bspl` (a database with one SPLN object, modbLoadSpl 0x43b990) of the `Spline`
 * folders (config.gm `SplinePath`) and loads them; the game finds them by name (0x488070), e.g. the button
 * animations of the menus. */
#include <stdlib.h>
#include <string.h>
#include "gm.h"
#include "mem.h"
#include "tio.h"
#include "mod.h"
#include "spline.h"
#include "splfile.h"

#define SPL_MAX 0x80

static SPLENTRY s_spl[SPL_MAX];     /* 0x1486868, 0x48 bytes each */
static int s_nSpl;                  /* 0x1486860 */

/* the numbers of a text file in order (tiohReadInt / tiohReadFloat over its lines) */
typedef struct NUMS {
    const char *p;
    int ok;
} NUMS;

static double nextNum(NUMS *n)
{
    char *end;
    double v;
    while (*n->p && !(*n->p == '-' || *n->p == '+' || *n->p == '.' || (*n->p >= '0' && *n->p <= '9')))
        n->p++;
    if (!*n->p) {
        n->ok = 0;
        return 0.0;
    }
    v = strtod(n->p, &end);
    if (end == n->p) {
        n->ok = 0;
        return 0.0;
    }
    n->p = end;
    return v;
}

/* @ 0x415ae0  "N", then the Bezier segments as N blocks of four points (start, out handle, in handle, end; a
 * block starts where the one before ended), then two numbers (a, b): a 0x421 spline of N + 1 keys */
SPLINE *r3dSplImportTxt(const char *path)
{
    char *text = (char *)tioLoadFile(path, NULL);
    float key[8];
    SPLINE *s = NULL;
    NUMS n;
    int count, i;
    if (!text)
        return NULL;
    n.p = text;
    n.ok = 1;
    count = (int)nextNum(&n);
    if (count && n.ok) {
        s = splCreate(0x421, 0, 0);
        memset(key, 0, sizeof(key));
        key[2] = (float)nextNum(&n);        /* first key: its in handle 1 to the left */
        key[3] = (float)nextNum(&n);
        key[4] = key[2] - 1.0f;
        key[5] = key[3];
        key[6] = (float)nextNum(&n);
        key[7] = (float)nextNum(&n);
        splInsertKey(s, 0, key);
        for (i = 1; i < count; i++) {
            key[4] = (float)nextNum(&n);
            key[5] = (float)nextNum(&n);
            key[2] = (float)nextNum(&n);
            key[3] = (float)nextNum(&n);
            nextNum(&n);                    /* the next block's start, the same point */
            nextNum(&n);
            key[6] = (float)nextNum(&n);
            key[7] = (float)nextNum(&n);
            splInsertKey(s, i, key);
        }
        key[4] = (float)nextNum(&n);        /* last key: its out handle 1 to the right */
        key[5] = (float)nextNum(&n);
        key[2] = (float)nextNum(&n);
        key[3] = (float)nextNum(&n);
        key[6] = key[2] + 1.0f;
        key[7] = key[3];
        splInsertKey(s, i, key);
        s->a = (int)nextNum(&n);
        s->b = (int)nextNum(&n);
        if (!n.ok) {
            splFree(s);
            s = NULL;
        }
    }
    memFree(text);
    return s;
}

static const char *fileExt(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot ? dot + 1 : "";
}

/* @ 0x488210 */
static int addEntry(const char *dir, const char *file)
{
    SPLENTRY *e;
    char *dot;
    if (s_nSpl >= SPL_MAX)
        return 0;
    e = &s_spl[s_nSpl++];
    memset(e, 0, sizeof(*e));
    _snprintf(e->path, sizeof(e->path), "%s\\%s", dir, file);
    e->path[sizeof(e->path) - 1] = 0;
    lstrcpynA(e->name, file, sizeof(e->name));
    dot = strrchr(e->name, '.');
    if (dot)
        *dot = 0;
    return 1;
}

/* @ 0x4880c0  the .spl / .bspl files of a folder (in the packs and on the disk) */
static int scanFolder(const char *dir)
{
    char mask[MAX_PATH], name[0x100];
    int i;
    _snprintf(mask, sizeof(mask), "%s\\*.*", dir);
    mask[sizeof(mask) - 1] = 0;
    for (i = 0; tioFindFile(mask, i, name); i++)
        if ((!_stricmp(fileExt(name), "spl") || !_stricmp(fileExt(name), "bspl")) && !addEntry(dir, name))
            return 0;
    return 1;
}

/* @ 0x487f70  _GM_INIT_SPLINES */
int splInitTable(void)
{
    const char *dir;
    int i;
    for (i = 0; (dir = pathGet("Spline", i, 0)) != NULL; i++)
        scanFolder(dir);
    for (i = 0; i < s_nSpl; i++) {
        SPLENTRY *e = &s_spl[i];
        const char *ext = fileExt(e->path);
        if (!_stricmp(ext, "spl"))
            e->spline = r3dSplImportTxt(e->path);
        else if (!_stricmp(ext, "bspl"))
            e->spline = modbLoadSpl(e->path);
        else
            return 1;
        if (!e->spline)
            e->name[0] = 0;
    }
    return 1;
}

void splTermTable(void)
{
    int i;
    for (i = 0; i < s_nSpl; i++)
        splFree(s_spl[i].spline);
    s_nSpl = 0;
}

/* @ 0x488070 */
SPLENTRY *splFind(const char *name)
{
    int i;
    for (i = 0; i < s_nSpl; i++)
        if (!_stricmp(s_spl[i].name, name))
            return &s_spl[i];
    return NULL;
}
